#include "./CBCamera.hlsli"
#include "./VertexInput.hlsli"

Texture2D ReflectionTexture : register(t0);

struct PixelShaderInput
{
	float4 Position : SV_POSITION;
	float Strength : TEXCOORD0;
	float Spread : TEXCOORD1; // TRIAL
	float4 Trial : TEXCOORD2; // TRIAL
};

PixelShaderInput VS(VertexShaderInput input)
{
	PixelShaderInput output;

	output.Position = mul(float4(input.Position, 1.0f), ViewProjection);
	output.Strength = input.UV.x;
	output.Spread = input.UV.y;
	output.Trial = input.Color;

	return output;
}

// Reflection is drawn at size of screen, with left and right exchanged.
float4 PS(PixelShaderInput input) : SV_TARGET
{
	float2 pos = float2(ViewSize.x - input.Position.x, input.Position.y);
	if (input.Strength >= 1.0f || input.Spread == 0.0f)
		return float4(ReflectionTexture.Load(int3(pos, 0)).xyz, input.Strength);

	// Polished stone: draw the reflection out to soft upright streaks. Take only what lies below on the screen, where the
	// reflection goes up from the floor: above its far edge the picture shows what is behind the wall. Bright parts win.
	float size = input.Spread * ViewSize.y * saturate(input.Position.w / (input.Trial.z * 16384.0f));
	float4 sum = 0.0f;
	for (int i = 0; i < 9; i++)
	{
		float2 offset = float2(((i % 3) - 1) * 0.12f, 1.0f) * (size * i / 8.0f);
		float3 part = ReflectionTexture.Load(int3(pos + offset, 0)).xyz;
		sum += float4(part, 1.0f) * Luma(part);
	}

	float3 color = sum.xyz / max(sum.w, 0.001f);
	return float4(color, saturate(input.Strength * input.Trial.y * 4.0f * smoothstep(0.0f, input.Trial.x, Luma(color))));
}
