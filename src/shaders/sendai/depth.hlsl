#include "shader_defs.h"
#include "draw_common.hlsli"

cbuffer FrameData : register(b0)
{
    row_major float4x4 viewProj;
};

cbuffer DrawRoot : register(b1)
{
    uint drawId;
};

Texture2D pbrTextures[PBR_N_TEXTURES_DESCRIPTORS] : register(t0, space1);
SamplerState defaultSampler : register(s0);

struct VSIn
{
    float3 pos : POSITION;
    float2 uv : TEXCOORD0;
};

struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};

VSOut VSMain(VSIn v)
{
    DrawData d = draws[drawId];

    VSOut o;
    float3 worldPos;
    o.pos = TransformToClip(v.pos, d.world, viewProj, worldPos);

    // Only masked materials need UVs; the branch is uniform per draw.
    o.uv = float2(0.0, 0.0);
    [branch]
    if (d.alphaCutoff > 0.0)
    {
        o.uv = TransformUV(v.uv, d);
    }
    return o;
}

void PSMain(VSOut i)
{
    DrawData d = draws[drawId];
    float a = pbrTextures[d.albedoTex].Sample(defaultSampler, i.uv).a;
    if (a < d.alphaCutoff)
    {
        discard;
    }
}
