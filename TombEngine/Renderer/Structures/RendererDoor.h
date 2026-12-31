#pragma once
#include <SimpleMath.h>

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

	// Portal which can be looked through from the camera, with its bounds on the screen.
	struct RendererOpenPortal
	{
		short RoomNumber;
		Vector4 ViewPort;
	};
}
