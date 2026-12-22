#include "framework.h"
#include "Renderer/Renderer.h"

#include "Game/Setup.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Utils;

namespace TEN::Renderer
{
	static int GetGrownSize(int size)
	{
		return size + (size / 2) + 1024;
	}

	void Renderer::ClassifyMaterials()
	{
		// Tomb Editor writes a material per texture file, most of them with the same settings.
		const auto& materials = g_Level.Materials;
		_materialClasses.resize(materials.size());

		for (int i = 0; i < (int)materials.size(); i++)
		{
			_materialClasses[i] = i;
			for (int j = 0; j < i; j++)
			{
				if (_materialClasses[j] == j &&
					materials[j].Type == materials[i].Type &&
					materials[j].HasHeightMap == materials[i].HasHeightMap &&
					materials[j].HasAmbientOcclusionMap == materials[i].HasAmbientOcclusionMap &&
					materials[j].HasEmissiveMap == materials[i].HasEmissiveMap &&
					materials[j].Parameters0 == materials[i].Parameters0 &&
					materials[j].Parameters1 == materials[i].Parameters1 &&
					materials[j].Parameters2 == materials[i].Parameters2 &&
					materials[j].Parameters3 == materials[i].Parameters3)
				{
					_materialClasses[i] = j;
					break;
				}
			}
		}
	}

	bool Renderer::IsStaticBatched(int objectNumber)
	{
		return _staticBatchesReady && _currentMirror == nullptr && _staticIsBatched[Statics.GetIndex(objectNumber)];
	}

	void Renderer::ToggleStaticBatches()
	{
		_batchStatics = !_batchStatics;
		TENLog(std::string("Static batching ") + (_batchStatics ? "on" : "off"), LogLevel::Info);
	}

	void Renderer::TogglePortals()
	{
		_usePortals = !_usePortals;
		TENLog(std::string("Portal culling ") + (_usePortals ? "on" : "off"), LogLevel::Info);
	}

	// Every active room whose box touches the view frustum, nearest first, without walking portals.

	void Renderer::CollectRoomsInFrustum(RenderView& renderView, bool onlyRooms)
	{
		auto rooms = std::vector<std::pair<float, int>>{};
		for (int i = 0; i < (int)g_Level.Rooms.size(); i++)
		{
			const auto& box = _rooms[i].BoundingBox;
			bool isCameraRoom = (i == renderView.Camera.RoomNumber);

			if (!isCameraRoom && (!g_Level.Rooms[i].Active() ||
				!renderView.Camera.Frustum.AABBInFrustum(Vector3(box.Center) - Vector3(box.Extents), Vector3(box.Center) + Vector3(box.Extents))))
			{
				continue;
			}

			rooms.push_back({ isCameraRoom ? -1.0f : Vector3::Distance(renderView.Camera.WorldPosition, box.Center), i });
		}

		std::sort(rooms.begin(), rooms.end());

		for (const auto& [distance, roomNumber] : rooms)
		{
			auto& room = _rooms[roomNumber];
			room.Visited = true;
			renderView.RoomsToDraw.push_back(&room);

			CollectLightsForRoom(roomNumber, renderView);
			CollectDecalsForRoom(roomNumber, renderView);

			if (!onlyRooms)
			{
				CollectItems(roomNumber, renderView);
				CollectStatics(roomNumber, renderView);
				CollectEffects(roomNumber);
			}
		}
	}

	void Renderer::UpdateInstancedStatics(int count)
	{
		_cbInstancedStaticMeshBuffer.UpdateData(_stInstancedStaticMeshBuffer, _context.Get(), count * (int)sizeof(InstancedStaticMesh));
		_numConstantBufferUpdates++;
	}

	// Statics whose mesh appears once in the view are merged by texture, material and blend mode into one dynamic index
	// buffer. Their vertices carry the static's index, which selects world matrix, colors and lights in a structured buffer.

	void Renderer::PrepareStaticBatches(RenderView& view)
	{
		_staticBatchesReady = false;

		if (!_batchStatics || _staticObjects.empty() || view.SortedStaticsToDraw.empty())
			return;

		int staticCount = (int)_staticObjects.size();
		if (staticCount > _staticInstancesSize)
		{
			_staticInstancesSize = GetGrownSize(staticCount);
			_staticInstances.Reset();
			_staticInstancesView.Reset();

			auto desc = D3D11_BUFFER_DESC{};
			desc.ByteWidth = _staticInstancesSize * sizeof(InstancedStaticMesh);
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			desc.StructureByteStride = sizeof(InstancedStaticMesh);
			Utils::throwIfFailed(_device->CreateBuffer(&desc, nullptr, _staticInstances.GetAddressOf()));
			Utils::throwIfFailed(_device->CreateShaderResourceView(_staticInstances.Get(), nullptr, _staticInstancesView.GetAddressOf()));
		}

		_staticIsBatched.assign(staticCount, false);
		for (auto& batch : _staticBatches)
			batch.Indices.clear();

		auto mapped = D3D11_MAPPED_SUBRESOURCE{};
		if (FAILED(_context->Map(_staticInstances.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
			return;

		auto* instances = (InstancedStaticMesh*)mapped.pData;
		auto& instance = _stInstancedStaticMeshBuffer.StaticMeshes[0];

		for (const auto& [objectNumber, statics] : view.SortedStaticsToDraw)
		{
			if (statics.size() != 1)
				continue;

			auto& current = *statics[0];
			if (current.Color.w < ALPHA_BLEND_THRESHOLD)
				continue;

			int staticIndex = Statics.GetIndex(objectNumber);
			auto& object = _staticObjects[staticIndex].value();
			if (object.ObjectMeshes.empty())
				continue;

			const auto& mesh = *object.ObjectMeshes[0];
			if (std::any_of(mesh.Buckets.begin(), mesh.Buckets.end(), [](const RendererBucket& bucket) { return bucket.Animated; }))
				continue;

			instance.World = current.World;
			instance.Color = current.Color;
			instance.Ambient = _rooms[current.RoomNumber].AmbientLight;
			instance.LightMode = (int)mesh.LightMode;
			BindInstancedStaticLights(current.LightsToDraw, 0);
			memcpy(&instances[staticIndex], &instance, sizeof(InstancedStaticMesh));

			_staticIsBatched[staticIndex] = true;

			for (const auto& bucket : mesh.Buckets)
			{
				if (bucket.NumVertices == 0 ||
					(bucket.BlendMode != BlendMode::Opaque && bucket.BlendMode != BlendMode::AlphaTest &&
					 bucket.BlendMode != BlendMode::FastAlphaBlend && bucket.BlendMode != BlendMode::Additive))
				{
					continue;
				}

				StaticBatch* batch = nullptr;
				for (auto& candidate : _staticBatches)
				{
					// An unused batch of an earlier frame can be taken over.
					if (candidate.Indices.empty())
						candidate.Bucket = &bucket;

					if (candidate.Bucket->Texture == bucket.Texture && candidate.Bucket->BlendMode == bucket.BlendMode &&
						_materialClasses[candidate.Bucket->MaterialIndex] == _materialClasses[bucket.MaterialIndex])
					{
						batch = &candidate;
						break;
					}
				}

				if (batch == nullptr)
				{
					batch = &_staticBatches.emplace_back();
					batch->Bucket = &bucket;
				}

				auto first = _staticsIndices.begin() + bucket.StartIndex;
				batch->Indices.insert(batch->Indices.end(), first, first + bucket.NumIndices);
			}
		}

		_context->Unmap(_staticInstances.Get(), 0);

		int indexCount = 0;
		for (auto& batch : _staticBatches)
		{
			batch.StartIndex = indexCount;
			batch.NumIndices = (int)batch.Indices.size();
			indexCount += batch.NumIndices;
		}

		if (indexCount > _staticBatchIndexBufferSize)
		{
			_staticBatchIndexBufferSize = GetGrownSize(indexCount);
			_staticBatchIndexBuffer.Reset();

			auto desc = D3D11_BUFFER_DESC{};
			desc.ByteWidth = _staticBatchIndexBufferSize * sizeof(int);
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			Utils::throwIfFailed(_device->CreateBuffer(&desc, nullptr, _staticBatchIndexBuffer.GetAddressOf()));
		}

		if (indexCount > 0)
		{
			Utils::throwIfFailed(_context->Map(_staticBatchIndexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
			for (const auto& batch : _staticBatches)
			{
				if (batch.NumIndices > 0)
					memcpy((int*)mapped.pData + batch.StartIndex, batch.Indices.data(), batch.NumIndices * sizeof(int));
			}

			_context->Unmap(_staticBatchIndexBuffer.Get(), 0);
		}

		_staticBatchesReady = true;
	}

	void Renderer::DrawStaticBatches(RendererPass rendererPass)
	{
		if (rendererPass == RendererPass::GBuffer)
			_shaders.Bind(Shader::GBufferBatchedStatics);
		else
			_shaders.Bind(Shader::BatchedStatics);

		_context->IASetIndexBuffer(_staticBatchIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
		_context->VSSetShaderResources((int)TextureRegister::StaticInstances, 1, _staticInstancesView.GetAddressOf());
		_context->PSSetShaderResources((int)TextureRegister::StaticInstances, 1, _staticInstancesView.GetAddressOf());

		for (const auto& batch : _staticBatches)
		{
			if (batch.NumIndices == 0)
				continue;

			const auto& bucket = *batch.Bucket;
			int passes = (rendererPass == RendererPass::Opaque && bucket.BlendMode == BlendMode::AlphaTest) ? 2 : 1;

			for (int i = 0; i < passes; i++)
			{
				if (!SetupBlendModeAndAlphaTest(bucket.BlendMode, rendererPass, i))
					continue;

				BindBucketTextures(bucket, TextureSource::Statics, false);
				BindMaterial(bucket.MaterialIndex, false);
				DrawIndexedTriangles(batch.NumIndices, batch.StartIndex, 0);
				_numInstancedStaticsDrawCalls++;
			}
		}
	}
}
