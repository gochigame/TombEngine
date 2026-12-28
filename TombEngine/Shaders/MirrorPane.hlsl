#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

Texture2D ReflectionTexture : register(t0);

float4 VS(VertexShaderInput input) : SV_POSITION
{
	return mul(float4(input.Position, 1.0f), ViewProjection);
}

// Reflection is drawn at size of screen, with left and right exchanged.
float4 PS(float4 position : SV_POSITION) : SV_TARGET
{
	return float4(ReflectionTexture.Load(int3(ViewSize.x - position.x, position.y, 0)).xyz, 1.0f);
}
