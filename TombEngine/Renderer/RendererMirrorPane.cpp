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
	constexpr auto PANE_CUT_DISTANCE   = 0.5f; // Distance before the face at which the picture is reflected and cut.

	// Gets rectangle of what is seen of pane before near plane. If nothing is, left is greater than right.
	static Vector4 GetPaneScreenRect(const RendererMirrorPane& pane, const RenderViewCamera& camera)
	{
		auto rect = Vector4(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
		auto addPoint = [&rect](const Vector4& point)
		{
			rect.x = std::min(rect.x, point.x / point.w);
			rect.y = std::min(rect.y, point.y / point.w);
			rect.z = std::max(rect.z, point.x / point.w);
			rect.w = std::max(rect.w, point.y / point.w);
		};

		for (int i = 0; i < pane.Vertices.size(); i += 3)
		{
			Vector4 points[3] = {};
			for (int j = 0; j < 3; j++)
			{
				const auto& vertex = pane.Vertices[i + j];
				points[j] = Vector4::Transform(Vector4(vertex.x, vertex.y, vertex.z, 1.0f), camera.ViewProjection);
			}

			for (int j = 0; j < 3; j++)
			{
				const auto& point = points[j];
				const auto& nextPoint = points[(j + 1) % 3];

				if (point.w >= camera.NearPlane)
					addPoint(point);

				if ((point.w >= camera.NearPlane) != (nextPoint.w >= camera.NearPlane))
					addPoint(Vector4::Lerp(point, nextPoint, (camera.NearPlane - point.w) / (nextPoint.w - point.w)));
			}
		}

		return rect;
	}

	void Renderer::InitializeMirrorPanes()
	{
		for (auto& room : _rooms)
			room.MirrorPanes.clear();

		for (const auto& mirror : g_Level.Mirrors)
		{
			if (!mirror.IsPane() || mirror.RoomNumber < 0 || mirror.RoomNumber >= g_Level.Rooms.size())
				continue;

			const auto& room = g_Level.Rooms[mirror.RoomNumber];
			auto roomPos = Vector3(room.Position.x, room.Position.y, room.Position.z);

			auto pane = RendererMirrorPane{};
			pane.RoomNumber = mirror.RoomNumber;

			// Leave out what lies in the face's plane, e.g. a wall of the room behind it. Reflect in the plane of the cut, not in
			// the face, or one looks through the gap between a frame and its reflection.
			pane.Plane = mirror.Plane;
			pane.Plane.w -= PANE_CUT_DISTANCE;

			for (const auto& bucket : room.buckets)
			{
				for (const auto& poly : bucket.polygons)
				{
					auto vertices = std::vector<Vector3>{};
					for (int index : poly.indices)
					{
						auto vertex = room.positions[index] + roomPos;
						if (abs(mirror.Plane.DotCoordinate(vertex)) <= PANE_PLANE_DISTANCE)
							vertices.push_back(vertex);
					}

					if (vertices.size() != poly.indices.size())
						continue;

					// Same triangles as the face itself, so that both have the same depth. A gap between them would not do: far from
					// the level's origin, depth is too coarse for it.
					if (vertices.size() == 4)
						pane.Vertices.insert(pane.Vertices.end(), { vertices[0], vertices[1], vertices[3], vertices[2], vertices[3], vertices[1] });
					else
						pane.Vertices.insert(pane.Vertices.end(), { vertices[0], vertices[1], vertices[2] });
				}
			}

			if (pane.Vertices.empty())
			{
				TENLog("Mirror in room " + std::to_string(mirror.RoomNumber) + " has no face in its plane.", LogLevel::Warning);
				continue;
			}

			_rooms[mirror.RoomNumber].MirrorPanes.push_back(pane);
		}
	}

	// Finds the panes in view and draws the scene behind each into its render target.
	// Rooms keep only one list of what is drawn, so it must be called before the main view is collected.
	void Renderer::DrawMirrorPanes(RenderView& view)
	{
		auto& panes = _mirrorPanesToDraw;
		panes.clear();

		// Rooms are cut to whole pixels, so leave one at each edge.
		auto pixel = Vector2(2.0f / _graphicsDevice->GetScreenWidth(), 2.0f / _graphicsDevice->GetScreenHeight());

		for (auto& room : _rooms)
		{
			for (auto& pane : room.MirrorPanes)
			{
				if (pane.Plane.DotCoordinate(view.Camera.WorldPosition) <= 0.0f)
					continue;

				auto rect = GetPaneScreenRect(pane, view.Camera);
				pane.ScreenRect = Vector4(
					std::max(rect.x - pixel.x, -1.0f), std::max(rect.y - pixel.y, -1.0f),
					std::min(rect.z + pixel.x, 1.0f), std::min(rect.w + pixel.y, 1.0f));
				if (pane.ScreenRect.x < pane.ScreenRect.z && pane.ScreenRect.y < pane.ScreenRect.w)
					panes.push_back(&pane);
			}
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
					_graphicsDevice->GetScreenWidth(), _graphicsDevice->GetScreenHeight(), SurfaceFormat::SF_RGBA8_Unorm, false, DepthFormat::None));
			}

			DrawSceneBehindPane(*panes[i], *_mirrorRenderTargets[i], view);
		}
	}

	void Renderer::DrawSceneBehindPane(const RendererMirrorPane& pane, IRenderSurface2D& target, const RenderView& view)
	{
		// Reflect camera itself, not the scene: its picture is the reflection with left and right exchanged, which the
		// pane's shader turns back. So faces keep their winding, and all shaders and cull modes work as they are.
		auto reflection = Matrix::CreateReflection(pane.Plane);

		auto mirrorView = view;
		auto& camera = mirrorView.Camera;
		camera.RoomNumber = pane.RoomNumber;
		camera.WorldPosition = Vector3::Transform(view.Camera.WorldPosition, reflection);
		camera.WorldDirection = Vector3::TransformNormal(view.Camera.View.Invert().Forward(), reflection);
		camera.View = reflection * view.Camera.View * Matrix::CreateScale(-1.0f, 1.0f, 1.0f);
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

		// Main view clears its depth later, so it can be used here.
		auto* depthTarget = _renderTarget->GetDepthTarget();
		_graphicsDevice->BindRenderTarget(target.GetRenderTarget(), depthTarget);
		_graphicsDevice->ClearRenderTarget2D(target.GetRenderTarget(), Colors::Black);
		_graphicsDevice->ClearDepthStencil(depthTarget, DepthStencilClearFlags::DepthAndStencil, DEPTH_FAR, 0);
		_graphicsDevice->SetViewport(mirrorView.Viewport);
		_graphicsDevice->SetScissor(mirrorView.Viewport);

		// Horizon is a small mesh around camera, so draw it before pane's plane cuts the view.
		UpdateCameraConstantBuffer(mirrorView, false);
		DrawHorizonAndSky(depthTarget, mirrorView);

		// Move near plane into pane's plane. Otherwise what stands between camera and pane would hide the reflection.
		// Depth is reversed: it is 1 where w - z is 0, so the plane goes into w - z. The far corner stays at depth 0.
		auto clip = Vector4::Transform(
			Vector4(pane.Plane.x, pane.Plane.y, pane.Plane.z, pane.Plane.w), camera.View.Invert().Transpose());
		auto corner = Vector4::Transform(
			Vector4((clip.x < 0.0f) ? -1.0f : 1.0f, (clip.y < 0.0f) ? -1.0f : 1.0f, DEPTH_FAR, 1.0f), camera.Projection.Invert());
		clip *= -corner.z / corner.Dot(clip);
		camera.Projection._13 = camera.Projection._14 - clip.x;
		camera.Projection._23 = camera.Projection._24 - clip.y;
		camera.Projection._33 = camera.Projection._34 - clip.z;
		camera.Projection._43 = camera.Projection._44 - clip.w;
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
		for (int i = 0; i < _mirrorPanesToDraw.size(); i++)
		{
			const auto& vertices = _mirrorPanesToDraw[i]->Vertices;

			SetBlendMode(BlendMode::Opaque);
			SetCullMode(CullMode::NoneNearer); // Picture lies in the face it is drawn over.
			_shaders.Bind(Shader::MirrorPane);
			_graphicsDevice->SetPrimitiveType(PrimitiveType::TriangleList);
			_graphicsDevice->SetInputLayout(_vertexInputLayout.get());
			BindRenderTargetAsTexture(TextureRegister::ColorMap, _mirrorRenderTargets[i]->GetRenderTarget(), SamplerStateRegister::PointWrap);

			BeginPrimitiveBatch();
			for (int j = 0; j < vertices.size(); j += 3)
			{
				Vertex triangle[3] = {};
				for (int k = 0; k < 3; k++)
					triangle[k].Position = vertices[j + k];

				_primitiveBatch->DrawTriangle(triangle[0], triangle[1], triangle[2]);
				_numDrawCalls++;
			}
			EndPrimitiveBatch();

			SetCullMode(CullMode::CounterClockwise);
		}
	}
}
