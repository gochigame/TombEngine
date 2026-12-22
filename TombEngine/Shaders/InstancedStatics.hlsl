#include "./Math.hlsli"
#include "./CBCamera.hlsli"
#include "./CBInstancedStatics.hlsli"
#include "./ShaderLight.hlsli"
#include "./VertexEffects.hlsli"
#include "./VertexInput.hlsli"
#include "./Blending.hlsli"
#include "./Shadows.hlsli"
#include "./AnimatedTextures.hlsli"
#include "./Materials.hlsli"

struct PixelShaderInput
{
	float4 Position: SV_POSITION;
	float3 WorldPosition: POSITION0;
	float3 Normal: NORMAL;
	float2 UV: TEXCOORD0;
	float4 Color: COLOR;
	float Sheen : SHEEN;
	float4 PositionCopy : TEXCOORD1;
	float4 FogBulbs : TEXCOORD2;
	float DistanceFog : FOG;
	float3 Tangent: TANGENT;
    float3 Binormal : BINORMAL;
    float3 FaceNormal : TEXCOORD3;
#ifdef BATCHED
	nointerpolation uint InstanceID : STATICINDEX;
#else
	uint InstanceID : SV_InstanceID;
#endif
};

struct PixelShaderOutput
{
	float4 Color: SV_TARGET0;
};

Texture2D Texture : register(t0);
SamplerState Sampler : register(s0);

Texture2D NormalTexture : register(t1);
SamplerState NormalTextureSampler : register(s1);

#ifdef BATCHED
// CombineLights reading lights from the structured buffer without copying all of them.
float3 CombineBatchedLights(float3 ambient, float3 vertex, float3 tex, float3 pos, float3 normal, float sheen, 
	uint id, int numLights, float fogBulbsDensity, float3 emissive, float specular, float roughness)
{
	float3 diffuse = 0;
	float3 shadow  = 0;
	float3 spec    = 0;

	int lightTypeMask = (numLights & ~LT_MASK);
	numLights = numLights & LT_MASK;
	
	for (int i = 0; i < numLights; i++)
	{
		if (lightTypeMask & LT_MASK_SUN)
		{
			float isSun = step(0.5f, float(StaticMeshes[id].InstancedStaticLights[i].Type == LT_SUN));
			diffuse += isSun * DoDirectionalLight(pos, normal, StaticMeshes[id].InstancedStaticLights[i]);
            spec += isSun * DoSpecularSun(normal, StaticMeshes[id].InstancedStaticLights[i], sheen, specular, roughness);
        }

		if (lightTypeMask & LT_MASK_POINT)
		{
			float isPoint = step(0.5f, float(StaticMeshes[id].InstancedStaticLights[i].Type == LT_POINT));
			diffuse += isPoint * DoPointLight(pos, normal, StaticMeshes[id].InstancedStaticLights[i]);
            spec += isPoint * DoSpecularPoint(pos, normal, StaticMeshes[id].InstancedStaticLights[i], sheen, specular, roughness);
        }

		if (lightTypeMask & LT_MASK_SPOT)
		{
			float isSpot = step(0.5f, float(StaticMeshes[id].InstancedStaticLights[i].Type == LT_SPOT));
			diffuse += isSpot * DoSpotLight(pos, normal, StaticMeshes[id].InstancedStaticLights[i]);
            spec += isSpot * DoSpecularSpot(pos, normal, StaticMeshes[id].InstancedStaticLights[i], sheen, specular, roughness);
        }
		
		if (lightTypeMask & LT_MASK_SHADOW)
		{
			float isShadow = step(0.5f, float(StaticMeshes[id].InstancedStaticLights[i].Type == LT_SHADOW));
			shadow += isShadow * DoShadowLight(pos, normal, StaticMeshes[id].InstancedStaticLights[i]);
		}
	}

	shadow = saturate(shadow);
	diffuse *= tex;

	float3 ambTex = (ambient - shadow) * tex;
    float3 combined = ambTex + diffuse + spec + emissive;

	combined -= float3(fogBulbsDensity, fogBulbsDensity, fogBulbsDensity);
	
	return saturate(combined * vertex);
}

PixelShaderInput VS(VertexShaderInput input)
{
	uint InstanceID = GetBatchedStaticIndex(input.BoneIndex);
#else
PixelShaderInput VS(VertexShaderInput input, uint InstanceID : SV_InstanceID)
{
#endif
	PixelShaderInput output;

	float wibble = Wibble(input.Effects, DecodeHash(input.AnimationFrameOffsetIndexHash));
	float3 pos = Move(input.Position, input.Effects, wibble);
	float3 col = Glow(input.Color.xyz, input.Effects, wibble);

	float4 worldPosition = (mul(float4(pos, 1.0f), StaticMeshes[InstanceID].World));

    output.Position = mul(worldPosition, ViewProjection);
    output.UV = GetUVPossiblyAnimated(input.UV, DecodeIndexInPoly(input.Effects), DecodeAnimationFrameOffset(input.AnimationFrameOffsetIndexHash));
    output.WorldPosition = worldPosition;
	output.Color = float4(col, input.Color.w);
	output.Color *= StaticMeshes[InstanceID].Color;
	output.PositionCopy = output.Position;
    output.Sheen = DecodeSheen(input.Effects);
	output.InstanceID = InstanceID;

    output.Normal = normalize(mul(input.Normal.xyz, (float3x3) StaticMeshes[InstanceID].World).xyz);
    output.Tangent = normalize(mul(input.Tangent.xyz, (float3x3) StaticMeshes[InstanceID].World).xyz);
    output.Binormal = SafeNormalize(mul(cross(input.Normal.xyz, input.Tangent.xyz), (float3x3) StaticMeshes[InstanceID].World).xyz);
    output.FaceNormal = normalize(mul(input.FaceNormal.xyz, (float3x3) StaticMeshes[InstanceID].World).xyz);
   
	output.FogBulbs = DoFogBulbsForVertex(worldPosition);
	output.DistanceFog = DoDistanceFogForVertex(worldPosition);

	return output;
}

PixelShaderOutput PS(PixelShaderInput input)
{
	PixelShaderOutput output;
	
    input.UV = ConvertAnimUV(input.UV);

    // Apply parallax mapping
    float3x3 TBNf = float3x3(input.Tangent, input.Binormal, input.FaceNormal);
    input.UV = ParallaxOcclusionMapping(TBNf, input.WorldPosition, input.UV);

    float4 ORSH = ConvertAnimOSRH(ORSHTexture.Sample(ORSHSampler, input.UV));
    float ambientOcclusion = ORSH.x;
    float roughness = ORSH.y;
    float specular = ORSH.z;
	
    float3 emissive = EmissiveTexture.Sample(EmissiveSampler, input.UV).xyz;

	float3x3 TBN = float3x3(input.Tangent, input.Binormal, input.Normal);
	float3 normal = ConvertAnimNormal(UnpackNormalMap(NormalTexture.Sample(NormalTextureSampler, input.UV)));
	normal = EnsureNormal(mul(normal, TBN), input.WorldPosition);

	float4 tex = Texture.Sample(Sampler, input.UV);
	DoAlphaTest(tex);
	
	uint mode = StaticMeshes[input.InstanceID].LightInfo.y;
	uint numLights = StaticMeshes[input.InstanceID].LightInfo.x;
	
    // Material effects
    tex.xyz = CalculateReflections(input.WorldPosition, tex.xyz, normal, specular);
	
    // Ambient occlusion
    float occlusion = CalculateOcclusion(GetSamplePosition(input.PositionCopy), tex.w);
    occlusion *= ambientOcclusion;

	float3 color = (mode == 0) ?
#ifdef BATCHED
		CombineBatchedLights(
#else
		CombineLights(
#endif
			StaticMeshes[input.InstanceID].AmbientLight.xyz,
			input.Color.xyz,
			tex.xyz, 
			input.WorldPosition, 
			normal, 
			input.Sheen,
#ifdef BATCHED
			input.InstanceID,
#else
			StaticMeshes[input.InstanceID].InstancedStaticLights,
#endif
			numLights,
			input.FogBulbs.w, 
			emissive, 
			specular, 
			roughness) :
		StaticLight(input.Color.xyz, tex.xyz, input.FogBulbs.w, emissive);

	color = DoShadow(input.WorldPosition, normal, color, -0.5f);
	color = DoBlobShadows(input.WorldPosition, color);

	output.Color = float4(color * occlusion, tex.w);
	output.Color = DoFogBulbsForPixel(output.Color, float4(input.FogBulbs.xyz, 1.0f));
	output.Color = DoDistanceFogForPixel(output.Color, FogColor, input.DistanceFog);
	output.Color.w *= input.Color.w;

	return output;
}
