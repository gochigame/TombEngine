#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

// The picture lies in the face it is drawn over, so bring it nearer by a few steps of the depth buffer.
// As depth is reversed, a factor does it at any distance: it brings a face nearer by a millionth of its distance.
#define DEPTH_FACTOR 1.000001f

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
	output.Position.z *= DEPTH_FACTOR;
	output.Strength = input.UV.x;

	return output;
}

// Reflection is drawn at size of screen, with left and right exchanged.
float4 PS(PixelShaderInput input) : SV_TARGET
{
	return float4(ReflectionTexture.Load(int3(ViewSize.x - input.Position.x, input.Position.y, 0)).xyz, input.Strength);
}
