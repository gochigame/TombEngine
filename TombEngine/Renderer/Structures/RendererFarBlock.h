#pragma once
#include <SimpleMath.h>

namespace TEN::Renderer::Structures
{
	using namespace DirectX;
	using namespace DirectX::SimpleMath;

	// Square of the level with a simple form for the distance: mesh of the room `RoomNumber`, which no portal needs to lead to.
	// While it is far, rooms which lie only in far blocks are neither searched nor drawn.
	struct RendererFarBlock
	{
		int	  RoomNumber = 0;
		bool  IsFar		 = false;
		bool  HasArea	 = false;		  // Without, it is what lies beyond the level: always far.
		Vector2 Min		 = Vector2::Zero; // World X and Z.
		Vector2 Max		 = Vector2::Zero;
		float Distance	 = 0.0f;		  // From camera to nearest point of area.
		BoundingBox Aabb = {};			  // Of the mesh.
	};
}
