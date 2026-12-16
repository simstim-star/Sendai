#include "draw_common.hlsli"

cbuffer CullData : register(b0)
{
    float4 planes[6];    // world space, normalized, pointing inward (inside = dot(n, p) + d >= 0)
    uint drawCount;
    uint maskedBaseOffset;
};

// One thread per draw candidate. Each survivor appends one command to one of two lists:
//   opaque (alphaCutoff == 0) :   counter at byte 0, commands start at OPAQUE_BASE (8)
//   masked (alphaCutoff  > 0) :   counter at byte 4, commands start at maskedBase (set by the CPU)
//
// cullOutput Layout
//
//   0         4         8                 
//   +---------+---------+
//   | opaque  | masked  |  HEADER
//   | counter | counter |                24
//   +---------+---------+-----------------+
//   | opaque cmd 0                        |   OPAQUE_BASE = 8
//   +-------------------------------------+
//   | opaque cmd 1                        |   OPAQUE_BASE + 1 * COMMAND_STRIDE
//   +-------------------------------------+
//   | ...                                 |
//   +-------------------------------------+
//   | opaque cmd (MAX_CANDIDATES - 1)     |   worst case: every candidate is opaque
//   +-------------------------------------+
//   | masked cmd 0                        |   maskedBase
//   +-------------------------------------+
//   | masked cmd 1                        |   maskedBase + 1 * COMMAND_STRIDE
//   +-------------------------------------+
//   | ...                                 |
//   +-------------------------------------+
//
// command layout, matches CreateCommandSignature in gpu_cull.c:
//
//   +0   uint  drawId                 - root constant (Args[0])
//   +4   uint  IndexCountPerInstance  -
//   +8   uint  InstanceCount           |  (Args[1])
//   +12  uint  StartIndexLocation      |  https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_draw_indexed_arguments
//   +16  int   BaseVertexLocation      |
//   +20  uint  StartInstanceLocation  -
//
RWByteAddressBuffer cullOutput : register(u0);

static const uint COMMAND_STRIDE = 24;
static const uint OPAQUE_BASE = 8;

[numthreads(64, 1, 1)]
void CSMain(uint drawIndex : SV_DispatchThreadID)
{
    if (drawIndex >= drawCount)
    {
        return;
    }

    DrawData candidate = draws[drawIndex];

    float3 centerInWorldCoords = mul(float4(candidate.aabbCenter, 1.0), candidate.world).xyz;
    float3 halfExtentsInWorldCoords = abs(candidate.world[0].xyz) * candidate.aabbExtents.x
                            + abs(candidate.world[1].xyz) * candidate.aabbExtents.y
                            + abs(candidate.world[2].xyz) * candidate.aabbExtents.z;
    
    /* see notes/cull_shader.png to understand the loop */
    [unroll]
    for (int planeIndex = 0; planeIndex < 6; ++planeIndex)
    {
        float3 planeNormal = planes[planeIndex].xyz;
        float planeDistance = planes[planeIndex].w;

        float centerDistance = dot(planeNormal, centerInWorldCoords) + planeDistance;
        float boxRadius = dot(abs(planeNormal), halfExtentsInWorldCoords);

        if (centerDistance + boxRadius < 0.0)
        {
            return;
        }
    }

    const uint isMasked = (candidate.alphaCutoff > 0.0) ? 1u : 0u;

    uint commandSlot;
    cullOutput.InterlockedAdd(isMasked * 4, 1, commandSlot);

    const uint commandOffset = (isMasked ? maskedBaseOffset : OPAQUE_BASE) + commandSlot * COMMAND_STRIDE;
    cullOutput.Store(commandOffset + 0, drawIndex);
    cullOutput.Store(commandOffset + 4, candidate.indexCount);
    cullOutput.Store(commandOffset + 8, 1);
    cullOutput.Store(commandOffset + 12, candidate.startIndex);
    cullOutput.Store(commandOffset + 16, asuint(candidate.baseVertex));
    cullOutput.Store(commandOffset + 20, 0);
}