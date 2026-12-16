#pragma once

#include "render_types.h"

typedef struct R_Core R_Core;
typedef struct S_Scene S_Scene;

// mirrors DrawData in draw_common.hlsli 
// one entry per mesh chunk
typedef struct R_DrawData
{
	XMMATRIX World;
	XMMATRIX Normal;

	XMFLOAT3 AabbCenter;
	UINT32 IndexCount;
	XMFLOAT3 AabbExtents;
	UINT32 StartIndex;
	INT32 BaseVertex;
	UINT32 Pad0[3];

	R_PBRConstantBuffer Material;
	UINT32 Pad1;
} R_DrawData;

// size needs to be multible of 4 (will be used in a D3D12_ROOT_CONSTANTS)
typedef struct R_CullConstants
{
	XMFLOAT4 Planes[6];
	UINT32 DrawCount;
	UINT32 MaskedCommandsOffset;
} R_CullConstants;

typedef struct R_GpuCull
{
	BOOL bFreezeFrustum;
	XMFLOAT4 FrozenPlanes[6];
	BOOL bFrustumValid;

	UINT DrawCandidatesCount;
	DXGI_FORMAT IndexFormat;

	ID3D12RootSignature *RootSignCull;
	ID3D12PipelineState *PsoCull;

	ID3D12RootSignature *RootSignDraw;
	ID3D12PipelineState *PsoDepthOpaque;
	ID3D12PipelineState *PsoDepthMasked;
	ID3D12PipelineState *PsoMain;
	ID3D12PipelineState *PsoMainWire;

	ID3D12CommandSignature *CmdSig;

	ID3D12Resource *DrawCandidatesBuffer[FRAME_COUNT];
	R_DrawData *DrawCandidatesMapped[FRAME_COUNT];
	ID3D12Resource *OutputBuffer;
	D3D12_RESOURCE_STATES OutputState;

	// used to reset the counters in cullOutput header
	ID3D12Resource *ZeroBuffer;
} R_GpuCull;

VOID R_GpuCull_Init(R_Core *Renderer);
VOID R_GpuCull_Destroy(R_GpuCull *GpuCull);

VOID XM_CALLCONV CmdList_RegisterCulledDraw(R_Core *Renderer, CONST S_Scene *Scene, CONST FXMMATRIX View, CONST CXMMATRIX Proj);