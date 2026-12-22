#ifndef CBINSTANCEDSTATICSSHADER
#define CBINSTANCEDSTATICSSHADER

#include "./ShaderLight.hlsli"

#define INSTANCED_STATIC_MESH_BUCKET_SIZE 100

struct InstancedStatic
{
    float4x4 World;
    float4 Color;
    float4 AmbientLight;
    ShaderLight InstancedStaticLights[MAX_LIGHTS_PER_ITEM];
    uint4 LightInfo;
};

#ifdef BATCHED

StructuredBuffer<InstancedStatic> StaticMeshes : register(t14);

uint GetBatchedStaticIndex(uint4 boneIndex)
{
    return boneIndex.x | (boneIndex.y << 8) | (boneIndex.z << 16);
}

#else

cbuffer CBInstancedStatics : register(b3)
{
    InstancedStatic StaticMeshes[INSTANCED_STATIC_MESH_BUCKET_SIZE];
};

#endif

#endif // CBINSTANCEDSTATICSSHADER