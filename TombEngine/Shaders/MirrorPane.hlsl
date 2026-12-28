#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

// The picture lies in the face it is drawn over, so bring it nearer by a few steps of the depth buffer.
#define DEPTH_OFFSET 2.5e-7f

Texture2D ReflectionTexture : register(t0);

float4 VS(VertexShaderInput input) : SV_POSITION
{
	float4 position = mul(float4(input.Position, 1.0f), ViewProjection);
	position.z -= DEPTH_OFFSET * position.w;

	return position;
}

// Reflection is drawn at size of screen, with left and right exchanged.
float4 PS(float4 position : SV_POSITION) : SV_TARGET
{
	return float4(ReflectionTexture.Load(int3(ViewSize.x - position.x, position.y, 0)).xyz, 1.0f);
}
