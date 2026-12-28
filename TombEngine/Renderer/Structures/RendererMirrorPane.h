#pragma once

namespace TEN::Renderer::Structures
{
	// Faces of a room with one material in a mirror's plane.
	struct RendererMirrorPane
	{
		int					 RoomNumber = 0;
		int					 MaterialIndex = 0;
		Plane				 Plane		= SimpleMath::Plane(); // Normal points to viewer.
		std::vector<Vector3> Vertices	= {};				   // 3 for each triangle.

		// Set for every frame.
		Vector4			  ScreenRect   = Vector4::Zero; // Left, bottom, right, top; -1 to 1.
		SimpleMath::Plane PicturePlane = SimpleMath::Plane();
		float			  Strength	   = 1.0f;			// 1 = mirror, less = face's own picture shows through.
	};

	// Reflection shared by all panes in one plane.
	struct RendererMirrorPicture
	{
		std::vector<RendererMirrorPane*> Panes		= {};
		Vector4							 ScreenRect = Vector4::Zero; // Around those of all panes.
		float							 Strength	= 0.0f;			 // Highest of all panes.
		bool							 BehindDoor = false;		 // All panes are only seen through shut doors.
	};
}
