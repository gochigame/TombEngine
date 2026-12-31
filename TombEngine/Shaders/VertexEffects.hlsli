#include "./Math.hlsli"

#define WIBBLE_FRAME_PERIOD 64.0f

static float DecodeGlow(uint effect)
{
    return float((effect >> 0) & 255) / 255.0f;
}

static float DecodeMove(uint effect)
{
    return float((effect >> 8) & 255) / 255.0f;
}

static float DecodeWeight(uint effect)
{
    return float((effect >> 24) & 1);
}

static int DecodeIndexInPoly(uint effect)
{
    return int((effect >> 25) & 3);
}

static float DecodeSheen(uint effect)
{
    return float((effect >> 16) & 255) / 255.0f;
}

static int DecodeAnimationFrameOffset(uint animationFrameOffsetIndexHash)
{
    return int((animationFrameOffsetIndexHash >> 24) & 255);
}

static int DecodeHash(uint animationFrameOffsetIndexHash)
{
    return int(animationFrameOffsetIndexHash & 255);
}

float Wibble(uint effect, int hash)
{
    float glow = DecodeGlow(effect);
    float move = DecodeMove(effect);
    
    float enabled = (glow + move) > 0.0f ? 1.0f : 0.0f;
    
    float phaseOffset = (float) hash * (1.0f / 256.0f);
    
    float phase = frac(InterpolatedFrame / WIBBLE_FRAME_PERIOD + phaseOffset);

    float wibble = sin(phase * PI2); // [-1,1]
    return wibble * enabled;
}

float GetWaterEffectDepthFactor(float3 position, float3 cameraPosition, float effectDepth)
{
    float depth = max(0.0f, position.y - cameraPosition.y);
    return saturate(depth / max(effectDepth, 1.0f));
}

float3 Glow(float3 color, uint effect, float wibble)
{
    float glow = DecodeGlow(effect);

    float shouldGlow = step(0.0f, glow);
    float intensity = glow * lerp(-0.5f, 1.0f, wibble * 0.5f + 0.5f) * 0.5f;
    float3 glowEffect = float3(intensity, intensity, intensity) * shouldGlow;

    return color + glowEffect;
}

float3 Move(float3 position, uint effect, float wibble)
{
    float move = DecodeMove(effect);
    float weight = DecodeWeight(effect);
    
    float shouldMove = step(0.0f, move) * step(0.0f, weight);
    float offset = wibble * move * weight * 128.0f * shouldMove;

    return position + float3(0.0f, offset, 0.0f);
}

// Lawns are stacked level sheets, numbered from lowest (1) to highest (7) by level compiler. 0 is any other face.
#define SHEET_SPACING (46.0f / 7.0f)

static int DecodeSheet(uint effect)
{
    return int((effect >> 27) & 7);
}

// With distance, sheets that add least to the picture sink into the ground, where they are not shaded: 1 to 3, which
// those above hide, then 7, which is nearly empty.
float3 SinkSheet(float3 position, uint effect, float3 cameraPosition)
{
    int sheet = DecodeSheet(effect);
    if (sheet == 0 || (sheet > 3 && sheet < 7))
        return position;

    float2 range = (sheet == 7) ? float2(14.0f, 18.0f) : float2(6.0f, 8.0f);
    float amount = saturate((distance(position, cameraPosition) / 1024.0f - range.x) / (range.y - range.x));

    return position + float3(0.0f, amount * (sheet * SHEET_SPACING + 32.0f), 0.0f);
}
