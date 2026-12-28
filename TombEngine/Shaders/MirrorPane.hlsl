#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

Texture2D ReflectionTexture : register(t0);

struct PixelShaderInput
{
	float4 Position : SV_POSITION;
	float Strength : TEXCOORD0;
};

PixelShaderInput VS(VertexShaderInput input)
{
	PixelShaderInput output;

	output.Position = mul(float4(input.Position, 1.0f), ViewProjection);
	output.Strength = input.UV.x;

	return output;
}

// Reflection is drawn at size of screen, with left and right exchanged.
float4 PS(PixelShaderInput input) : SV_TARGET
{
	return float4(ReflectionTexture.Load(int3(ViewSize.x - input.Position.x, input.Position.y, 0)).xyz, input.Strength);
}
