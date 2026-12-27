#pragma once

namespace TEN::Renderer::Structures
{
	struct RendererMirrorPane
	{
		int					 RoomNumber = 0;
		Plane				 Plane		= SimpleMath::Plane(); // Normal points to viewer.
		std::vector<Vector3> Vertices	= {};				   // 3 for each triangle.

		Vector4 ScreenRect = Vector4::Zero; // Left, bottom, right, top; -1 to 1. Set for every frame.
	};
}
