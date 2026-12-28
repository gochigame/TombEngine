#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

// The picture lies in the face it is drawn over, so bring it nearer by a few steps of the depth buffer.
#define DEPTH_OFFSET 2.5e-7f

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
	output.Position.z -= DEPTH_OFFSET * output.Position.w;
	output.Strength = input.UV.x;

	return output;
}

// Reflection is drawn at size of screen, with left and right exchanged.
float4 PS(PixelShaderInput input) : SV_TARGET
{
	return float4(ReflectionTexture.Load(int3(ViewSize.x - input.Position.x, input.Position.y, 0)).xyz, input.Strength);
}
