#include "framework.h"
#include "Renderer/Renderer.h"

#include "Game/camera.h"
#include "Specific/level.h"

// Mirrors whose record reflects nothing by itself (all reflection flags off): the faces of the mirror's room which lie in
// the mirror's plane are panes. The scene is drawn a second time from behind such a pane, and the pane shows that picture.
// Unlike mirrors which draw objects a second time behind the wall, they need no space there, end at their edges, and show
// the room and its neighbors.

namespace TEN::Renderer
{
	constexpr auto PANE_COUNT_MAX	   = 4;	   // Panes drawn in one frame. The largest on the screen win.
	constexpr auto PANE_PLANE_DISTANCE = 1.0f; // Distance of a face's corners from the mirror's plane.
	constexpr auto PANE_OFFSET		   = 2.0f; // Distance of the picture before the face, against depth fighting.

	static bool IsPaneMirror(const MirrorData& mirror)
	{
		return !(mirror.ReflectPlayer || mirror.ReflectMoveables || mirror.ReflectStatics || mirror.ReflectSprites || mirror.ReflectLights);
	}

	void Renderer::InitializeMirrorPanes()
	{
		_mirrorPanes.clear();

		for (const auto& mirror : g_Level.Mirrors)
		{
			if (!IsPaneMirror(mirror) || mirror.RoomNumber < 0 || mirror.RoomNumber >= g_Level.Rooms.size())
				continue;

			const auto& room = g_Level.Rooms[mirror.RoomNumber];
			auto roomPos = Vector3(room.Position.x, room.Position.y, room.Position.z);

			auto pane = RendererMirrorPane{};
			pane.RoomNumber = mirror.RoomNumber;
			pane.Plane = mirror.Plane;

			for (const auto& bucket : room.buckets)
			{
				for (const auto& poly : bucket.polygons)
				{
					auto vertices = std::vector<Vector3>{};
					for (int index : poly.indices)
					{
						auto vertex = room.positions[index] + roomPos;
						if (abs(mirror.Plane.DotCoordinate(vertex)) <= PANE_PLANE_DISTANCE)
							vertices.push_back(vertex + (mirror.Plane.Normal() * PANE_OFFSET));
					}

					if (vertices.size() != poly.indices.size())
						continue;

					for (int i = 2; i < vertices.size(); i++)
						pane.Vertices.insert(pane.Vertices.end(), { vertices[0], vertices[i - 1], vertices[i] });
				}
			}

			if (pane.Vertices.empty())
			{
				TENLog("Mirror in room " + std::to_string(mirror.RoomNumber) + " has no face in its plane.", LogLevel::Warning);
				continue;
			}

			_mirrorPanes.push_back(pane);
		}
	}

	// Finds the panes in view and draws the scene behind each into its render target.
	// Rooms keep only one list of what is drawn, so it must be called before the main view is collected.
	void Renderer::DrawMirrorPanes(RenderView& view)
	{
		if (_mirrorPanes.empty())
			return;

		auto panes = std::vector<RendererMirrorPane*>{};
		for (auto& pane : _mirrorPanes)
		{
			pane.Target = NO_VALUE;
			if (pane.Plane.DotCoordinate(view.Camera.WorldPosition) <= PANE_OFFSET)
				continue;

			// Get rectangle of pane on screen. If pane reaches behind camera, take whole screen.
			auto rect = Vector4(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
			for (const auto& vertex : pane.Vertices)
			{
				auto point = Vector4::Transform(Vector4(vertex.x, vertex.y, vertex.z, 1.0f), view.Camera.ViewProjection);
				if (point.w < view.Camera.NearPlane)
				{
					rect = Vector4(-1.0f, -1.0f, 1.0f, 1.0f);
					break;
				}

				rect.x = std::min(rect.x, point.x / point.w);
				rect.y = std::min(rect.y, point.y / point.w);
				rect.z = std::max(rect.z, point.x / point.w);
				rect.w = std::max(rect.w, point.y / point.w);
			}

			pane.ScreenRect = Vector4(std::max(rect.x, -1.0f), std::max(rect.y, -1.0f), std::min(rect.z, 1.0f), std::min(rect.w, 1.0f));
			if (pane.ScreenRect.x < pane.ScreenRect.z && pane.ScreenRect.y < pane.ScreenRect.w)
				panes.push_back(&pane);
		}

		if (panes.empty())
			return;

		// Leave out panes in rooms which aren't seen, or only through portals beside the pane.
		CollectRooms(view, true);
		panes.erase(std::remove_if(panes.begin(), panes.end(), [this](const RendererMirrorPane* pane)
		{
			const auto& rect = pane->ScreenRect;
			const auto& ports = _rooms[pane->RoomNumber].WalkedViewPorts;
			return std::none_of(ports.begin(), ports.end(), [&rect](const Vector4& port)
			{
				return (port.x < rect.z && port.z > rect.x && port.y < rect.w && port.w > rect.y);
			});
		}), panes.end());
		view.Clear();

		auto getArea = [](const RendererMirrorPane* pane)
		{
			return ((pane->ScreenRect.z - pane->ScreenRect.x) * (pane->ScreenRect.w - pane->ScreenRect.y));
		};
		std::stable_sort(panes.begin(), panes.end(), [&](const RendererMirrorPane* pane0, const RendererMirrorPane* pane1)
		{
			return (getArea(pane0) > getArea(pane1));
		});

		if (panes.size() > PANE_COUNT_MAX)
			panes.resize(PANE_COUNT_MAX);

		for (int i = 0; i < panes.size(); i++)
		{
			if (i >= _mirrorRenderTargets.size())
			{
				_mirrorRenderTargets.push_back(_graphicsDevice->CreateRenderSurface2D(
					_graphicsDevice->GetScreenWidth(), _graphicsDevice->GetScreenHeight(), SurfaceFormat::SF_RGBA8_Unorm, false, DepthFormat::Depth32));
			}

			DrawSceneBehindPane(*panes[i], *_mirrorRenderTargets[i], view);
			panes[i]->Target = i;
		}
	}

	void Renderer::DrawSceneBehindPane(const RendererMirrorPane& pane, IRenderSurface2D& target, const RenderView& view)
	{
		// Reflect camera itself, not the scene: its picture is the reflection with left and right exchanged, which the
		// pane's shader turns back. So faces keep their winding, and all shaders and cull modes work as they are.
		auto reflection = Matrix::CreateReflection(pane.Plane);
		auto inverseView = view.Camera.View.Invert();
		auto dir = Vector3::TransformNormal(inverseView.Forward(), reflection);
		auto up = Vector3::TransformNormal(inverseView.Up(), reflection);

		auto mirrorView = view;
		auto& camera = mirrorView.Camera;
		camera.RoomNumber = pane.RoomNumber;
		camera.WorldPosition = Vector3::Transform(view.Camera.WorldPosition, reflection);
		camera.WorldDirection = dir;
		camera.View = Matrix::CreateLookAt(camera.WorldPosition, camera.WorldPosition + (dir * BLOCK(10)), up);
		camera.ViewProjection = camera.View * camera.Projection;

		// Narrow frustum to pane, so that objects which aren't seen in it aren't collected.
		auto rect = Vector4(-pane.ScreenRect.z, pane.ScreenRect.y, -pane.ScreenRect.x, pane.ScreenRect.w);
		auto crop = Matrix::Identity;
		crop._11 = 2.0f / (rect.z - rect.x);
		crop._22 = 2.0f / (rect.w - rect.y);
		crop._41 = -(rect.z + rect.x) / (rect.z - rect.x);
		crop._42 = -(rect.w + rect.y) / (rect.w - rect.y);
		camera.Frustum.Update(camera.View, camera.Projection * crop);

		CollectRooms(mirrorView, false, rect);
		UpdateLaraAnimations(false);
		UpdateItemAnimations(mirrorView);
		CollectLightsForCamera();

		_graphicsDevice->BindRenderTarget(target.GetRenderTarget(), target.GetDepthTarget());
		_graphicsDevice->ClearRenderTarget2D(target.GetRenderTarget(), Colors::Black);
		_graphicsDevice->ClearDepthStencil(target.GetDepthTarget(), DepthStencilClearFlags::DepthAndStencil, 1.0f, 0);
		_graphicsDevice->SetViewport(mirrorView.Viewport);
		_graphicsDevice->SetScissor(mirrorView.Viewport);

		// Horizon is a small mesh around camera, so draw it before pane's plane cuts the view.
		UpdateCameraConstantBuffer(mirrorView, false);
		DrawHorizonAndSky(target.GetDepthTarget(), mirrorView);

		// Move near plane into pane's plane. Otherwise what stands between camera and pane would hide the reflection.
		auto clip = Vector4::Transform(
			Vector4(pane.Plane.x, pane.Plane.y, pane.Plane.z, pane.Plane.w), camera.View.Invert().Transpose());
		auto corner = Vector4::Transform(
			Vector4((clip.x < 0.0f) ? -1.0f : 1.0f, (clip.y < 0.0f) ? -1.0f : 1.0f, 1.0f, 1.0f), camera.Projection.Invert());
		clip *= -corner.z / corner.Dot(clip);
		camera.Projection._13 = clip.x;
		camera.Projection._23 = clip.y;
		camera.Projection._33 = clip.z;
		camera.Projection._43 = clip.w;
		camera.ViewProjection = camera.View * camera.Projection;
		UpdateCameraConstantBuffer(mirrorView, false);

		// There is no G-buffer and no ambient occlusion here. Sprites are left out.
		PrepareStaticBatches(mirrorView);
		for (auto pass : { RendererPass::Opaque, RendererPass::Additive, RendererPass::CollectTransparentFaces })
		{
			SetBlendMode(BlendMode::Opaque);
			SetCullMode(CullMode::CounterClockwise);
			DrawRooms(mirrorView, pass);
			DrawObjects(pass, mirrorView, true, true, true, false);
		}

		SortTransparentFaces(mirrorView);
		DoRenderPass(RendererPass::Transparent, mirrorView, false);
		_staticBatchesReady = false;
	}

	void Renderer::DrawMirrorPanePictures()
	{
		for (const auto& pane : _mirrorPanes)
		{
			if (pane.Target == NO_VALUE)
				continue;

			SetBlendMode(BlendMode::Opaque);
			SetCullMode(CullMode::None);
			_shaders.Bind(Shader::MirrorPane);
			_graphicsDevice->SetPrimitiveType(PrimitiveType::TriangleList);
			_graphicsDevice->SetInputLayout(_vertexInputLayout.get());
			BindRenderTargetAsTexture(TextureRegister::ColorMap, _mirrorRenderTargets[pane.Target]->GetRenderTarget(), SamplerStateRegister::PointWrap);

			BeginPrimitiveBatch();
			for (int i = 0; i < pane.Vertices.size(); i += 3)
			{
				Vertex vertices[3] = {};
				for (int j = 0; j < 3; j++)
					vertices[j].Position = pane.Vertices[i + j];

				_primitiveBatch->DrawTriangle(vertices[0], vertices[1], vertices[2]);
				_numDrawCalls++;
			}
			EndPrimitiveBatch();

			SetCullMode(CullMode::CounterClockwise);
		}
	}
}
