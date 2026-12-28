#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

// Softness of polished floors. Three were tried; B is active:
//                 A      B      C
//   SOFT_LENGTH   0.05   0.12   0.25    Length of streaks from SOFT_DISTANCE on, as part of the screen's height.
//   SOFT_LUMA     0.6    0.7    0.8     Brightness from which on a reflection has its full strength; darker parts reflect weaker.
//   SOFT_GAIN     1.2    1.4    1.6     Factor on the material's strength.
#define SOFT_LENGTH		  0.12f
#define SOFT_LUMA		  0.7f
#define SOFT_GAIN		  1.4f

#define SOFT_DISTANCE	  4096.0f
#define SOFT_SAMPLE_COUNT 9

Texture2D ReflectionTexture : register(t0);

struct PixelShaderInput
{
	float4 Position : SV_POSITION;
	nointerpolation float Strength : TEXCOORD0; // Interpolated, a mirror's 1 comes out below 1 in places.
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
	float2 pos = float2(ViewSize.x - input.Position.x, input.Position.y);
	if (input.Strength >= 1.0f)
		return float4(ReflectionTexture.Load(int3(pos, 0)).xyz, input.Strength);

	// Polished floor: draw the reflection out to soft upright streaks. Take only what lies below on the screen: above the
	// floor's far edge, the picture shows what is behind the wall. Bright parts win, and black outside the picture counts nothing.
	float size = SOFT_LENGTH * ViewSize.y * saturate(input.Position.w / SOFT_DISTANCE);
	float4 sum = 0.0f;
	for (int i = 0; i < SOFT_SAMPLE_COUNT; i++)
	{
		float2 offset = float2(((i % 3) - 1) * 0.12f, 1.0f) * (size * i / (SOFT_SAMPLE_COUNT - 1));
		float3 part = ReflectionTexture.Load(int3(pos + offset, 0)).xyz;
		sum += float4(part, 1.0f) * Luma(part);
	}

	float3 color = sum.xyz / max(sum.w, 0.001f);
	return float4(color, saturate(input.Strength * SOFT_GAIN * smoothstep(0.0f, SOFT_LUMA, Luma(color))));
}
