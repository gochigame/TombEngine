#include "framework.h"
#include "Renderer/Renderer.h"

#include "Game/camera.h"
#include "Game/itemdata/door_data.h"
#include "Specific/level.h"

// Mirrors whose record reflects nothing by itself (all reflection flags off): the faces of the mirror's room which lie in
// the mirror's plane are panes. The scene is drawn a second time from behind such a pane, and the pane shows that picture.
// Unlike mirrors which draw objects a second time behind the wall, they need no space there, end at their edges, and show
// the room and its neighbors.
// The material property "MirrorStrength" sets how strong a face reflects: 1 or not defined = mirror, less = its own picture
// shows through, 0 = no pane. Panes of all rooms in one plane share a picture.

namespace TEN::Renderer
{
	constexpr auto PICTURE_COUNT_MAX   = 4;	   // Pictures drawn in one frame. Those not behind shut doors win, then the largest on the screen.
	constexpr auto PANE_PLANE_DISTANCE = 1.0f; // Distance of a face's corners from the mirror's plane.
	constexpr auto PANE_CUT_DISTANCE   = 0.5f; // Distance before the face at which the picture is reflected and cut.
	constexpr auto PANE_STRENGTH_NAME  = "MirrorStrength";

	// Farther from the camera (28 m), a pane's faces show only their own picture. All mirrors can be seen from a couple of dozen
	// meters away at most: farther ones are hidden by the level or only a few pixels large, but cost a search of all rooms.
	constexpr auto PANE_DISTANCE_MAX = BLOCK(12);

	static float GetMaterialMirrorStrength(int materialIndex)
	{
		const auto& material = g_Level.Materials[materialIndex];
		int index = material.GetPropertyIndex(PANE_STRENGTH_NAME);
		return ((index == NO_VALUE) ? 1.0f : std::clamp(material.GetProperty(index)->Value.x, 0.0f, 1.0f));
	}

	// Measured to the pane's nearest point, because polished floors are large.
	static bool IsPaneNear(const RendererMirrorPane& pane, const Vector3& pos)
	{
		auto nearestPoint = Vector3(pos);
		nearestPoint.Clamp(Vector3(pane.Aabb.Center) - Vector3(pane.Aabb.Extents), Vector3(pane.Aabb.Center) + Vector3(pane.Aabb.Extents));
		return (Vector3::DistanceSquared(pos, nearestPoint) <= SQUARE(PANE_DISTANCE_MAX));
	}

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
		_doorPortals.clear();
		for (auto& room : _rooms)
			room.MirrorPanes.clear();

		for (const auto& mirror : g_Level.Mirrors)
		{
			if (!mirror.IsPane() || mirror.RoomNumber < 0 || mirror.RoomNumber >= g_Level.Rooms.size())
				continue;

			const auto& room = g_Level.Rooms[mirror.RoomNumber];
			auto roomPos = Vector3(room.Position.x, room.Position.y, room.Position.z);

			bool hasFace = false;
			for (const auto& bucket : room.buckets)
			{
				auto pane = RendererMirrorPane{};
				pane.RoomNumber = mirror.RoomNumber;
				pane.MaterialIndex = bucket.materialIndex;

				// Leave out what lies in the face's plane, e.g. a wall of the room behind it or the ceiling of a room below. Reflect
				// in the plane of the cut, not in the face, or one looks through the gap between a frame and its reflection.
				pane.Plane = mirror.Plane;
				pane.Plane.w -= PANE_CUT_DISTANCE;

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

				if (pane.Vertices.empty())
					continue;

				BoundingBox::CreateFromPoints(pane.Aabb, pane.Vertices.size(), pane.Vertices.data(), sizeof(Vector3));
				_rooms[mirror.RoomNumber].MirrorPanes.push_back(pane);
				hasFace = true;
			}

			if (!hasFace)
			{
				TENLog("Mirror in room " + std::to_string(mirror.RoomNumber) + " has no face in its plane.", LogLevel::Warning);
			}
		}
	}

	// Gets portals which are filled by a shut door, from both sides.
	std::vector<RendererDoor*> Renderer::GetShutDoorPortals()
	{
		auto portals = std::vector<RendererDoor*>{};
		for (int i = 0; i < g_Level.Items.size(); i++)
		{
			const auto& item = g_Level.Items[i];
			if (item.ObjectNumber == NO_VALUE || item.RoomNumber == NO_VALUE || !item.Data.is<DOOR_DATA>())
				continue;

			// Lift doors never tell that they are open. A push/pull door shut by script still counts as opened, but isn't active.
			if (item.ObjectNumber == ID_LIFT_DOORS1 || item.ObjectNumber == ID_LIFT_DOORS2 ||
				(((const DOOR_DATA&)item.Data).opened && item.Status != ITEM_NOT_ACTIVE))
			{
				continue;
			}

			// Going through all portals takes long in large levels, so it is only done again if the door was moved.
			// Flipped rooms keep their portals: they are swapped as a whole, and both are searched.
			auto [it, isNew] = _doorPortals.try_emplace(i);
			auto& found = it->second;
			if (isNew || found.DoorPose != item.Pose || found.DoorRoomNumber != item.RoomNumber)
			{
				found = { item.Pose, item.RoomNumber, {} };

				// Portal must face the door, stand on its sill and be no wider than its sector. It lies at the sector's edge.
				auto sectorCenter = Vector3(
					(floor(item.Pose.Position.x / (float)BLOCK(1)) + 0.5f) * BLOCK(1), 0.0f,
					(floor(item.Pose.Position.z / (float)BLOCK(1)) + 0.5f) * BLOCK(1));
				short yaw = item.Pose.Orientation.y;
				for (auto& room : _rooms)
				{
					for (auto& portal : room.Doors)
					{
						const auto& box = portal.Aabb;
						if (abs((portal.Normal.x * phd_sin(yaw)) + (portal.Normal.z * phd_cos(yaw))) > 0.5f &&
							abs(box.Center.x - sectorCenter.x) + box.Extents.x <= BLOCK(0.5f) + 1.0f &&
							abs(box.Center.z - sectorCenter.z) + box.Extents.z <= BLOCK(0.5f) + 1.0f &&
							abs(box.Center.y + box.Extents.y - item.Pose.Position.y) <= CLICK(1))
						{
							found.Portals.push_back(&portal);
						}
					}
				}
			}

			portals.insert(portals.end(), found.Portals.begin(), found.Portals.end());
		}

		return portals;
	}

	// Finds the panes in view and draws the scene behind each into its render target.
	// Rooms keep only one list of what is drawn, so it must be called before the main view is collected.
	void Renderer::DrawMirrorPanes(RenderView& view)
	{
		auto& pictures = _mirrorPicturesToDraw;
		pictures.clear();

		auto panes = std::vector<RendererMirrorPane*>{};

		// Rooms are cut to whole pixels, so leave one at each edge.
		auto pixel = Vector2(2.0f / _graphicsDevice->GetScreenWidth(), 2.0f / _graphicsDevice->GetScreenHeight());

		for (auto& room : _rooms)
		{
			for (auto& pane : room.MirrorPanes)
			{
				pane.Strength = GetMaterialMirrorStrength(pane.MaterialIndex);
				if (pane.Strength == 0.0f)
					continue;

				// Water moves the faces of its room, so a picture in the face itself would not fit them.
				if (pane.Strength < 1.0f && (g_Level.Rooms[pane.RoomNumber].flags & ENV_FLAG_WATER))
					continue;

				if (pane.Plane.DotCoordinate(view.Camera.WorldPosition) <= 0.0f || !IsPaneNear(pane, view.Camera.WorldPosition))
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
		auto isHidden = [this](const RendererMirrorPane* pane)
		{
			const auto& rect = pane->ScreenRect;
			const auto& strips = _rooms[pane->RoomNumber].WalkedViewPorts;
			return std::none_of(strips.begin(), strips.end(), [&rect](const std::vector<Vector4>& ports)
			{
				return std::any_of(ports.begin(), ports.end(), [&rect](const Vector4& port)
				{
					return (port.x < rect.z && port.z > rect.x && port.y < rect.w && port.w > rect.y);
				});
			});
		};
		panes.erase(std::remove_if(panes.begin(), panes.end(), isHidden), panes.end());
		view.Clear();

		for (auto* pane : panes)
		{
			auto it = std::find_if(pictures.begin(), pictures.end(), [pane](const RendererMirrorPicture& picture)
			{
				return (picture.Panes[0]->Plane == pane->Plane);
			});

			if (it == pictures.end())
			{
				pictures.push_back({ { pane }, pane->ScreenRect, pane->Strength });
				continue;
			}

			it->Panes.push_back(pane);
			it->ScreenRect.x = std::min(it->ScreenRect.x, pane->ScreenRect.x);
			it->ScreenRect.y = std::min(it->ScreenRect.y, pane->ScreenRect.y);
			it->ScreenRect.z = std::max(it->ScreenRect.z, pane->ScreenRect.z);
			it->ScreenRect.w = std::max(it->ScreenRect.w, pane->ScreenRect.w);
			it->Strength = std::max(it->Strength, pane->Strength);
		}

		// If places are short, walk again with shut doors closed.
		if (pictures.size() > PICTURE_COUNT_MAX)
		{
			auto portals = GetShutDoorPortals();
			for (auto* portal : portals)
				portal->Shut = true;

			CollectRooms(view, true);
			for (auto& picture : pictures)
				picture.BehindDoor = std::all_of(picture.Panes.begin(), picture.Panes.end(), isHidden);
			view.Clear();

			for (auto* portal : portals)
				portal->Shut = false;
		}

		auto getArea = [](const RendererMirrorPicture& picture)
		{
			return ((picture.ScreenRect.z - picture.ScreenRect.x) * (picture.ScreenRect.w - picture.ScreenRect.y));
		};
		std::stable_sort(pictures.begin(), pictures.end(), [&](const RendererMirrorPicture& picture0, const RendererMirrorPicture& picture1)
		{
			if (picture0.BehindDoor != picture1.BehindDoor)
				return picture1.BehindDoor;

			return (getArea(picture0) > getArea(picture1));
		});

		if (pictures.size() > PICTURE_COUNT_MAX)
			pictures.resize(PICTURE_COUNT_MAX);

		for (int i = 0; i < pictures.size(); i++)
		{
			if (i >= _mirrorRenderTargets.size())
			{
				_mirrorRenderTargets.push_back(_graphicsDevice->CreateRenderSurface2D(
					_graphicsDevice->GetScreenWidth(), _graphicsDevice->GetScreenHeight(), SurfaceFormat::SF_RGBA8_Unorm, false, DepthFormat::None));
			}

			DrawMirrorPicture(pictures[i], *_mirrorRenderTargets[i], view);
		}
	}

	void Renderer::DrawMirrorPicture(const RendererMirrorPicture& picture, IRenderSurface2D& target, const RenderView& view)
	{
		const auto& pane = *picture.Panes[0];
		auto roomNumbers = std::vector<int>{};
		for (const auto* otherPane : picture.Panes)
			roomNumbers.push_back(otherPane->RoomNumber);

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
		auto rect = Vector4(-picture.ScreenRect.z, picture.ScreenRect.y, -picture.ScreenRect.x, picture.ScreenRect.w);
		auto crop = Matrix::Identity;
		crop._11 = 2.0f / (rect.z - rect.x);
		crop._22 = 2.0f / (rect.w - rect.y);
		crop._41 = -(rect.z + rect.x) / (rect.z - rect.x);
		crop._42 = -(rect.w + rect.y) / (rect.w - rect.y);
		camera.Frustum.Update(camera.View, camera.Projection * crop);

		CollectRooms(mirrorView, false, rect, roomNumbers);
		UpdateLaraAnimations(false);
		UpdateItemAnimations(mirrorView);
		CollectLightsForCamera();

		// Main view clears its depth later, so it can be used here.
		auto* depthTarget = _renderTarget->GetDepthTarget();
		_graphicsDevice->BindRenderTarget(target.GetRenderTarget(), depthTarget);
		_graphicsDevice->ClearRenderTarget2D(target.GetRenderTarget(), Colors::Black);
		_graphicsDevice->ClearDepthStencil(depthTarget, DepthStencilClearFlags::DepthAndStencil, DEPTH_FAR, 0);
		_graphicsDevice->SetViewport(mirrorView.Viewport);

		// Only the part which the panes show is needed. Clearing ignores it.
		_mirrorScissor = RendererRectangle(
			(int)floor((rect.x + 1.0f) * _graphicsDevice->GetScreenWidth() * 0.5f),
			(int)floor((1.0f - rect.w) * _graphicsDevice->GetScreenHeight() * 0.5f),
			(int)ceil((rect.z + 1.0f) * _graphicsDevice->GetScreenWidth() * 0.5f),
			(int)ceil((1.0f - rect.y) * _graphicsDevice->GetScreenHeight() * 0.5f));
		ResetScissor();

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

		_mirrorScissor = std::nullopt;
		ResetScissor();
	}

	void Renderer::DrawMirrorPanePictures()
	{
		for (int i = 0; i < _mirrorPicturesToDraw.size(); i++)
		{
			for (const auto* pane : _mirrorPicturesToDraw[i].Panes)
			{
				SetBlendMode((pane->Strength < 1.0f) ? BlendMode::AlphaBlend : BlendMode::Opaque);
				SetCullMode(CullMode::NoneNearer); // Picture lies in the face it is drawn over.
				_shaders.Bind(Shader::MirrorPane);
				_graphicsDevice->SetPrimitiveType(PrimitiveType::TriangleList);
				_graphicsDevice->SetInputLayout(_vertexInputLayout.get());
				BindRenderTargetAsTexture(TextureRegister::ColorMap, _mirrorRenderTargets[i]->GetRenderTarget(), SamplerStateRegister::PointWrap);

				BeginPrimitiveBatch();
				for (int j = 0; j < pane->Vertices.size(); j += 3)
				{
					Vertex triangle[3] = {};
					for (int k = 0; k < 3; k++)
					{
						triangle[k].Position = pane->Vertices[j + k];
						triangle[k].UV.x = pane->Strength;
					}

					_primitiveBatch->DrawTriangle(triangle[0], triangle[1], triangle[2]);
					_numDrawCalls++;
				}
				EndPrimitiveBatch();
			}

			SetBlendMode(BlendMode::Opaque);
			SetCullMode(CullMode::CounterClockwise);
		}
	}
}
