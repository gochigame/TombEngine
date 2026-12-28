#pragma once
#include <SimpleMath.h>

namespace TEN::Renderer::Structures
{
	using namespace DirectX;
	using namespace DirectX::SimpleMath;

	struct RendererDoor
	{
		bool Visited;
		bool InvisibleFromCamera;
		bool Shut = false; // Not walked through. Set only while mirror panes are ranked.
		float DotProduct;
		short RoomNumber;
		Vector3 Normal;
		Vector3 CameraToDoor;
		Vector4 AbsoluteVertices[4];
		BoundingBox Aabb; // Bounds of absolute vertices.
		Vector4 TransformedVertices[4];
	};
}
