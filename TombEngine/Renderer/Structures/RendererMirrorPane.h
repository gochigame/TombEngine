#pragma once

namespace TEN::Renderer::Structures
{
	struct RendererMirrorPane
	{
		int					 RoomNumber = 0;
		Plane				 Plane		= SimpleMath::Plane(); // Normal points to viewer.
		std::vector<Vector3> Vertices	= {};				   // 3 for each triangle.

		// Set for every frame.
		Vector4 ScreenRect = Vector4::Zero; // Left, bottom, right, top; -1 to 1.
		int		Target	   = NO_VALUE;
	};
}
