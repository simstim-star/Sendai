#ifndef DRAW_COMMON_HLSLI
#define DRAW_COMMON_HLSLI

// mirrors R_DrawData in gpu_cull.h
struct DrawData
{
    row_major float4x4 world;
    row_major float4x4 normalMatrix;

    float3 aabbCenter;   // local space
    uint indexCount;
    float3 aabbExtents;  // local space
    uint startIndex;
    int baseVertex;
    uint3 pad0;

    // R_PBRConstantBuffer
    float4 baseColor;
    float metallic;
    float roughness;
    float2 pad1;
    float3 emissive;
    float pad2;
    float2 uvOffset;
    float2 uvScale;
    float uvRotation;
    uint albedoTex;
    uint normalTex;
    uint metalRoughTex;
    uint aoTex;
    uint emissiveTex;
    float alphaCutoff;

    uint pad3;
};

StructuredBuffer<DrawData> draws : register(t0, space2);

// Shared by the depth pre-pass and the main pass so both produce bit-identical positions.
// Two vector*matrix products are cheaper than a matrix*matrix per vertex.
float4 TransformToClip(float3 localPos, row_major float4x4 world, row_major float4x4 viewProj, out float3 worldPos)
{
    precise float4 wp = mul(float4(localPos, 1.0), world);
    worldPos = wp.xyz;
    precise float4 clip = mul(wp, viewProj);
    return clip;
}

// KHR_texture_transform
float2 TransformUV(float2 uv, DrawData d)
{
    float s, c;
    sincos(d.uvRotation, s, c);
    float3x3 uvMatrix = float3x3(
        c * d.uvScale.x, s * d.uvScale.x, 0.0,
       -s * d.uvScale.y, c * d.uvScale.y, 0.0,
        d.uvOffset.x, d.uvOffset.y, 1.0
    );
    return mul(float3(uv, 1.0), uvMatrix).xy;
}

#endif
