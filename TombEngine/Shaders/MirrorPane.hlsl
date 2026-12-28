#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

// The picture lies in the face it is drawn over, so bring it nearer by a few steps of the depth buffer.
// As depth is reversed, a factor does it at any distance: it brings a face nearer by a millionth of its distance.
#define DEPTH_FACTOR 1.000001f

Texture2D ReflectionTexture : register(t0);

float4 VS(VertexShaderInput input) : SV_POSITION
{
	float4 position = mul(float4(input.Position, 1.0f), ViewProjection);
	position.z *= DEPTH_FACTOR;

	return position;
}

// Reflection is drawn at size of screen, with left and right exchanged.
float4 PS(float4 position : SV_POSITION) : SV_TARGET
{
	return float4(ReflectionTexture.Load(int3(ViewSize.x - position.x, position.y, 0)).xyz, 1.0f);
}
