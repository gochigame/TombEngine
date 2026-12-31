#pragma once
#include <array>
#include <vector>
#include <SimpleMath.h>
#include "Renderer/Graphics/IRenderTarget2D.h"
#include "Renderer/Structures/RendererBucket.h"
#include "Renderer/Structures/RendererDecal.h"
#include "Renderer/Structures/RendererDoor.h"
#include "Renderer/Structures/RendererEffect.h"
#include "Renderer/Structures/RendererItem.h"
#include "Renderer/Structures/RendererLight.h"
#include "Renderer/Structures/RendererMirrorPane.h"
#include "Renderer/Structures/RendererRectangle.h"
#include "Renderer/Structures/RendererStatic.h"

namespace TEN::Renderer::Structures
{
	using namespace DirectX;
	using namespace DirectX::SimpleMath;
	using namespace TEN::Renderer::Graphics;

	struct RendererRoom
	{
		static constexpr int VIEWPORT_STRIP_COUNT = 64;

		bool Visited;
		short RoomNumber;
		Vector4 AmbientLight;
		Vector4 ViewPort;
		std::array<std::vector<Vector4>, VIEWPORT_STRIP_COUNT> WalkedViewPorts; // By every vertical strip of the screen they reach into.
		std::vector<RendererOpenPortal> OpenPortals; // Set when room is first visited.
		std::vector<RendererBucket> Buckets;
		std::vector<RendererLight> Lights;
		std::vector<RendererStatic> Statics;
		std::vector<RendererStatic*> Guests; // Statics of other rooms which reach into this one. Belong to room number, not to flipped block.
		std::vector<RendererItem*> ItemsToDraw;
		std::vector<RendererEffect*> EffectsToDraw;
		std::vector<RendererStatic*> StaticsToDraw;
		std::vector<RendererLight*> LightsToDraw;
		std::vector<RendererDecal> Decals;
		std::vector<RendererDoor> Doors;
		std::vector<RendererMirrorPane> MirrorPanes;
		BoundingBox BoundingBox;
		RendererRectangle ClipBounds;
		std::vector<int> Neighbors;
		std::vector<int> FarBlocks; // Those it lies in. Same for both rooms of a flipped pair.
		bool IsFar = false; // All of them are far: not entered.
	};
}
