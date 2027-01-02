#pragma once
#include <vector>
#include <SimpleMath.h>
#include "Math/Objects/Pose.h"

namespace TEN::Renderer::Structures
{
	using namespace DirectX;
	using namespace DirectX::SimpleMath;

	struct RendererDoor
	{
		bool Shut = false; // Not walked through. Set only while mirror panes are ranked.
		short RoomNumber;
		Vector3 Normal;
		Vector4 AbsoluteVertices[4];
		BoundingBox Aabb; // Bounds of absolute vertices.
	};

	// Portals which a door fills when it is shut, from both sides, and where it stood when they were found.
	struct RendererDoorPortals
	{
		Pose DoorPose;
		int DoorRoomNumber = 0;
		std::vector<RendererDoor*> Portals;
	};

	// Portal which can be looked through from the camera, with its bounds on the screen.
	struct RendererOpenPortal
	{
		short RoomNumber;
		Vector4 ViewPort;
	};
}
