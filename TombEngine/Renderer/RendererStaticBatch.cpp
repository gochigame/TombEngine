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

	// Tomb Editor writes a material per texture file, most of them with the same settings. Scripts can change them, so
	// this is done for every frame.
	void Renderer::ClassifyMaterials()
	{
		const auto& materials = g_Level.Materials;

		_materialClasses.resize(materials.size());
		_materialClassProperties.clear();

		auto classMaterials = std::vector<int>{};
		for (int i = 0; i < (int)materials.size(); i++)
		{
			const auto& material = materials[i];
			auto properties = material.GetInterpolatedProperties(GetInterpolationFactor());

			int materialClass = 0;
			for (; materialClass < (int)classMaterials.size(); materialClass++)
			{
				const auto& other = materials[classMaterials[materialClass]];
				if (other.Type == material.Type &&
					other.HasHeightMap == material.HasHeightMap &&
					other.HasAmbientOcclusionMap == material.HasAmbientOcclusionMap &&
					other.HasEmissiveMap == material.HasEmissiveMap &&
					_materialClassProperties[materialClass] == properties)
				{
					break;
				}
			}

			if (materialClass == (int)classMaterials.size())
			{
				classMaterials.push_back(i);
				_materialClassProperties.push_back(properties);
			}

			_materialClasses[i] = materialClass;
		}
	}

	bool Renderer::IsStaticBatched(int objectNumber)
	{
		return (_staticBatchesReady && _currentMirror == nullptr && _staticIsBatched[Statics.GetIndex(objectNumber)]);
	}

	void Renderer::ToggleStaticBatches()
	{
		_batchStatics = !_batchStatics;
		TENLog(std::string("Static batching ") + (_batchStatics ? "on" : "off"), LogLevel::Info);
	}

	// Statics whose mesh appears once in the view are merged by texture, material and blend mode into one dynamic index
	// buffer. Their vertices carry the static's index, which selects world matrix, colors and lights in a structured
	// buffer. Sorted faces and mirrors use the usual way.
	void Renderer::PrepareStaticBatches(RenderView& view)
	{
		_staticBatchesReady = false;

		if (!_batchStatics || _staticObjects.empty() || view.SortedStaticsToDraw.empty())
			return;

		ClassifyMaterials();

		_staticIsBatched.assign(_staticObjects.size(), false);
		_staticInstances.resize(_staticObjects.size());
		for (auto& batch : _staticBatches)
			batch.Indices.clear();

		int instanceCount = 0;
		for (const auto& [objectNumber, statics] : view.SortedStaticsToDraw)
		{
			if (statics.size() != 1)
				continue;

			auto& current = *statics[0];
			if (current.Color.w < ALPHA_BLEND_THRESHOLD)
				continue;

			int staticIndex = Statics.GetIndex(objectNumber);
			const auto& object = *_staticObjects[staticIndex];
			if (object.ObjectMeshes.empty())
				continue;

			const auto& mesh = *object.ObjectMeshes[0];
			if (std::any_of(mesh.Buckets.begin(), mesh.Buckets.end(),
				[](const RendererBucket& bucket) { return (bucket.Animated || bucket.BlendMode == BlendMode::Distortion); }))
			{
				continue;
			}

			auto& instance = _stObjects.Objects[0];
			instance.World = current.World;
			instance.Color = current.Color;
			instance.AmbientLight = _rooms[current.RoomNumber].AmbientLight;
			instance.LightMode = (int)mesh.LightMode;
			BindInstancedStaticLights(current.LightsToDraw, 0);

			_staticInstances[staticIndex] = instance;
			_staticIsBatched[staticIndex] = true;
			instanceCount = std::max(instanceCount, staticIndex + 1);

			for (const auto& bucket : mesh.Buckets)
			{
				if (bucket.NumVertices == 0 ||
					(!IsBlendModeSupported(bucket.BlendMode, RendererPass::GBuffer) &&
					 !IsBlendModeSupported(bucket.BlendMode, RendererPass::Additive)))
				{
					continue;
				}

				StaticBatch* batch = nullptr;
				for (auto& candidate : _staticBatches)
				{
					// Unused batch of an earlier frame can be taken over.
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

		if (instanceCount == 0)
			return;

		_staticBatchIndices.clear();
		for (auto& batch : _staticBatches)
		{
			batch.StartIndex = (int)_staticBatchIndices.size();
			_staticBatchIndices.insert(_staticBatchIndices.end(), batch.Indices.begin(), batch.Indices.end());
		}

		if (instanceCount > _staticInstancesBufferSize)
		{
			_staticInstancesBufferSize = GetGrownSize(instanceCount);
			_staticInstancesBuffer = _graphicsDevice->CreateStructuredBuffer(sizeof(ObjectData), _staticInstancesBufferSize, L"StaticInstances");
		}

		_graphicsDevice->UpdateStructuredBuffer(_staticInstancesBuffer.get(), _staticInstances.data(), instanceCount);

		int indexCount = (int)_staticBatchIndices.size();
		if (indexCount > _staticBatchIndexBufferSize)
		{
			_staticBatchIndexBufferSize = GetGrownSize(indexCount);
			_staticBatchIndexBuffer = _graphicsDevice->CreateIndexBuffer(_staticBatchIndexBufferSize, nullptr);
		}

		if (indexCount > 0)
			_graphicsDevice->UpdateIndexBuffer(_staticBatchIndexBuffer.get(), indexCount, 0, _staticBatchIndices.data());

		_staticBatchesReady = true;
	}

	void Renderer::DrawStaticBatches(RendererPass rendererPass)
	{
		if (!_staticBatchesReady || _currentMirror != nullptr || _staticBatchIndices.empty())
			return;

		if (rendererPass == RendererPass::GBuffer)
		{
			_shaders.Bind(Shader::GBuffer);
			_shaders.Bind(Shader::GBufferBatchedStatics);
		}
		else
		{
			_shaders.Bind(Shader::BatchedStatics);
		}

		_graphicsDevice->BindIndexBuffer(_staticBatchIndexBuffer.get());
		_graphicsDevice->BindStructuredBuffer(ShaderStage::VertexShader, TextureRegister::StaticInstances, _staticInstancesBuffer.get());
		_graphicsDevice->BindStructuredBuffer(ShaderStage::PixelShader, TextureRegister::StaticInstances, _staticInstancesBuffer.get());

		for (const auto& batch : _staticBatches)
		{
			if (batch.Indices.empty())
				continue;

			const auto& bucket = *batch.Bucket;
			int passes = (rendererPass == RendererPass::Opaque && bucket.BlendMode == BlendMode::AlphaTest) ? 2 : 1;

			for (int i = 0; i < passes; i++)
			{
				if (!SetupBlendModeAndAlphaTest(bucket.BlendMode, rendererPass, i))
					continue;

				BindBucketTextures(bucket, TextureSource::Statics, false);
				BindMaterial(bucket.MaterialIndex, false);
				DrawIndexedTriangles((int)batch.Indices.size(), batch.StartIndex, 0);

				_numInstancedStaticsDrawCalls++;
			}
		}
	}
}
