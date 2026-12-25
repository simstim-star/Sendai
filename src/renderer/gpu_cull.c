#include "core/pch.h"

#include "gpu_cull.h"

#include "core/scene.h"
#include "dx_helpers/desc_helpers.h"
#include "error/error.h"
#include "mesh_chunk.h"
#include "renderer.h"
#include "shader.h"
#include "shaders/sendai/shader_defs.h"
#include "win32/win_path.h"

#include "dx_helpers/cmd_list_helpers.h"

#define GPUCULL_MAX_CANDIDATES 32768u
#define GPUCULL_COMMAND_STRIDE (sizeof(UINT) + sizeof(D3D12_DRAW_INDEXED_ARGUMENTS))
#define GPUCULL_HEADER_SIZE 8u // 4 bytes for opaque counter, 4 bytes for masked counter
#define GPUCULL_OPAQUE_COMMANDS_OFFSET GPUCULL_HEADER_SIZE
#define GPUCULL_MASKED_COMMANDS_OFFSET (GPUCULL_HEADER_SIZE + GPUCULL_MAX_CANDIDATES * GPUCULL_COMMAND_STRIDE)
#define GPUCULL_OUTPUT_SIZE (GPUCULL_HEADER_SIZE + 2u * GPUCULL_MAX_CANDIDATES * GPUCULL_COMMAND_STRIDE)

#define VEC3_LEN(x, y, z) (sqrtf(x * x + y * y + z * z))

// primitives without chunk data are submitted whole with a huge AABB, so they are never culled but still draw
static CONST R_MeshChunk WHOLE_PRIMITIVE = {0, 0, {0.0f, 0.0f, 0.0f}, {1.0e20f, 1.0e20f, 1.0e20f}};

enum
{
	DRAW_ROOTPARAM_FRAMEDATA_INDEX = 0,
	DRAW_ROOTPARAM_DRAWID_INDEX = 1,
	DRAW_ROOTPARAM_SCENEDATA_INDEX = 2,
	DRAW_ROOTPARAM_TEXTURES_INDEX = 3,
	DRAW_ROOTPARAM_IRRADIANCE_INDEX = 4,
	DRAW_ROOTPARAM_DRAWS_INDEX = 5,
	NUM_DRAW_ROOTPARAMS = 6,
};

enum
{
	CULL_ROOTPARAM_CONSTANTS_INDEX = 0,
	CULL_ROOTPARAM_DRAWS_INDEX = 1,
	CULL_ROOTPARAM_OUTPUT_INDEX = 2,
	NUM_CULL_ROOTPARAMS = 3,
};

static VOID CreateCullPipeline(R_Core *Renderer);
static VOID CreateDrawRootSignature(R_Core *Renderer);
static VOID CreateCommandSignature(R_Core *Renderer);
static VOID CreateDrawPipelines(R_Core *Renderer);

static VOID XM_CALLCONV ExtractFrustumPlanes(FXMMATRIX View, CXMMATRIX Proj, XMFLOAT4 OutPlanesWorldSpace[6]);
static UINT SetDrawCandidates(R_Core *CONST Renderer, CONST S_Scene *CONST Scene);

VOID
R_GpuCull_Init(R_Core *Renderer)
{
	R_GpuCull *GpuCull = &Renderer->GpuCull;
	memset(GpuCull, 0, sizeof(R_GpuCull));
	GpuCull->IndexFormat = DXGI_FORMAT_R32_UINT;

	HRESULT hr;

	CONST D3D12_HEAP_PROPERTIES UploadHeapProps = {.Type = D3D12_HEAP_TYPE_UPLOAD};
	CONST UINT64 CandidatesBufferWidth = GPUCULL_MAX_CANDIDATES * sizeof(R_DrawData);
	CONST D3D12_RESOURCE_DESC CandidatesBufferDesc = CD3DX12_RESOURCE_DESC_BUFFER(CandidatesBufferWidth, D3D12_RESOURCE_FLAG_NONE, 0);
	CONST D3D12_RANGE NoRead = {0};

	for (UINT Frame = 0; Frame < FRAME_COUNT; ++Frame)
	{
		hr =
			ID3D12Device_CreateCommittedResource(Renderer->Device, &UploadHeapProps, D3D12_HEAP_FLAG_NONE, &CandidatesBufferDesc,
												 D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, &GpuCull->DrawCandidatesBuffer[Frame]);
		ExitIfFailed(hr);

		hr = ID3D12Resource_Map(GpuCull->DrawCandidatesBuffer[Frame], 0, &NoRead, &GpuCull->DrawCandidatesMapped[Frame]);
		ExitIfFailed(hr);
	}

	CONST D3D12_HEAP_PROPERTIES DefaultHeap = {.Type = D3D12_HEAP_TYPE_DEFAULT};
	CONST D3D12_RESOURCE_DESC OutBufferDesc = CD3DX12_RESOURCE_DESC_BUFFER(GPUCULL_OUTPUT_SIZE, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, 0);
	hr = ID3D12Device_CreateCommittedResource(Renderer->Device, &DefaultHeap, D3D12_HEAP_FLAG_NONE, &OutBufferDesc, D3D12_RESOURCE_STATE_COMMON, NULL,
											  &IID_ID3D12Resource, &GpuCull->OutputBuffer);
	ExitIfFailed(hr);
	GpuCull->OutputState = D3D12_RESOURCE_STATE_COMMON;

	CONST D3D12_RESOURCE_DESC ZeroBufferDesc = CD3DX12_RESOURCE_DESC_BUFFER(GPUCULL_HEADER_SIZE, D3D12_RESOURCE_FLAG_NONE, 0);
	hr = ID3D12Device_CreateCommittedResource(Renderer->Device, &UploadHeapProps, D3D12_HEAP_FLAG_NONE, &ZeroBufferDesc,
											  D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, &GpuCull->ZeroBuffer);
	ExitIfFailed(hr);

	VOID *Zero = NULL;
	hr = ID3D12Resource_Map(GpuCull->ZeroBuffer, 0, &NoRead, &Zero);
	ExitIfFailed(hr);
	memset(Zero, 0, GPUCULL_HEADER_SIZE);
	ID3D12Resource_Unmap(GpuCull->ZeroBuffer, 0, NULL);

	CreateCullPipeline(Renderer);
	CreateDrawRootSignature(Renderer);
	CreateCommandSignature(Renderer);
	CreateDrawPipelines(Renderer);
}

VOID XM_CALLCONV
CmdList_RegisterCulledDraw(R_Core *Renderer, CONST S_Scene *Scene, CONST FXMMATRIX View, CONST CXMMATRIX Proj)
{
	R_GpuCull *GpuCull = &Renderer->GpuCull;
	GpuCull->DrawCandidatesCount = SetDrawCandidates(Renderer, Scene);
	if (GpuCull->DrawCandidatesCount == 0)
	{
		return;
	}

	if (!GpuCull->bFreezeFrustum || !GpuCull->bFrustumValid)
	{
		ExtractFrustumPlanes(View, Proj, GpuCull->FrozenPlanes);
		GpuCull->bFrustumValid = TRUE;
	}

	R_CullConstants CullConstants;
	memset(&CullConstants, 0, sizeof(CullConstants));
	memcpy(CullConstants.Planes, GpuCull->FrozenPlanes, sizeof(CullConstants.Planes));
	CullConstants.DrawCount = GpuCull->DrawCandidatesCount;
	CullConstants.MaskedCommandsOffset = GPUCULL_MASKED_COMMANDS_OFFSET;

	CONST D3D12_GPU_VIRTUAL_ADDRESS DrawDataAddress = ID3D12Resource_GetGPUVirtualAddress(GpuCull->DrawCandidatesBuffer[Renderer->FrameIndex]);
	CONST D3D12_GPU_VIRTUAL_ADDRESS OutputAddress = ID3D12Resource_GetGPUVirtualAddress(GpuCull->OutputBuffer);

	ID3D12GraphicsCommandList *CmdList = Renderer->CommandList;
	CmdList_RegisterTransition(CmdList, GpuCull->OutputBuffer, GpuCull->OutputState, D3D12_RESOURCE_STATE_COPY_DEST);
	ID3D12GraphicsCommandList_CopyBufferRegion(CmdList, GpuCull->OutputBuffer, 0, GpuCull->ZeroBuffer, 0, GPUCULL_HEADER_SIZE);
	CmdList_RegisterTransition(CmdList, GpuCull->OutputBuffer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

	ID3D12GraphicsCommandList_SetComputeRootSignature(CmdList, GpuCull->RootSignCull);
	ID3D12GraphicsCommandList_SetPipelineState(CmdList, GpuCull->PsoCull);
	ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(CmdList, CULL_ROOTPARAM_CONSTANTS_INDEX, sizeof(R_CullConstants) / 4, &CullConstants, 0);
	ID3D12GraphicsCommandList_SetComputeRootShaderResourceView(CmdList, CULL_ROOTPARAM_DRAWS_INDEX, DrawDataAddress);
	ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(CmdList, CULL_ROOTPARAM_OUTPUT_INDEX, OutputAddress);
	ID3D12GraphicsCommandList_Dispatch(CmdList, (GpuCull->DrawCandidatesCount + 63) / 64, 1, 1);

	CmdList_RegisterTransition(CmdList, GpuCull->OutputBuffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
	GpuCull->OutputState = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;

	ID3D12GraphicsCommandList_SetGraphicsRootSignature(CmdList, GpuCull->RootSignDraw);

	CONST XMMATRIX ViewProj = XM_MAT_MULT(*View, *Proj);
	XMFLOAT4X4 ViewProjFloat;
	XM_STORE_FLOAT4X4(&ViewProjFloat, ViewProj);

	ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(CmdList, DRAW_ROOTPARAM_FRAMEDATA_INDEX, 16, &ViewProjFloat, 0);
	CONST D3D12_GPU_VIRTUAL_ADDRESS SceneDataAddress = M_GpuAddress(Renderer->SceneDataUploadBuffer, Renderer->SceneDataOffset);
	ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(CmdList, DRAW_ROOTPARAM_SCENEDATA_INDEX, SceneDataAddress);

	D3D12_GPU_DESCRIPTOR_HANDLE TexturesHeapStart;
	ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(Renderer->TexturesHeap, &TexturesHeapStart);
	ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(CmdList, DRAW_ROOTPARAM_TEXTURES_INDEX, TexturesHeapStart);

	ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(CmdList, DRAW_ROOTPARAM_IRRADIANCE_INDEX, Renderer->IrradianceMap.GpuSrvHandle);
	ID3D12GraphicsCommandList_SetGraphicsRootShaderResourceView(CmdList, DRAW_ROOTPARAM_DRAWS_INDEX, DrawDataAddress);

	CONST D3D12_VERTEX_BUFFER_VIEW VertexBufferView = {
	  .BufferLocation = ID3D12Resource_GetGPUVirtualAddress(Renderer->VertexBufferDefault),
	  .SizeInBytes = (UINT)Renderer->CurrentVertexBufferOffset,
	  .StrideInBytes = sizeof(R_Vertex),
	};
	ID3D12GraphicsCommandList_IASetVertexBuffers(CmdList, 0, 1, &VertexBufferView);

	CONST D3D12_INDEX_BUFFER_VIEW IndexBufferView = {
	  .BufferLocation = ID3D12Resource_GetGPUVirtualAddress(Renderer->IndexBufferDefault),
	  .SizeInBytes = (UINT)Renderer->CurrentIndexBufferOffset,
	  .Format = DXGI_FORMAT_R32_UINT,
	};
	ID3D12GraphicsCommandList_IASetIndexBuffer(CmdList, &IndexBufferView);
	ID3D12GraphicsCommandList_IASetPrimitiveTopology(CmdList, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	// depth pre-pass
	if (Renderer->bDepthPrepass && Renderer->State != ERS_WIREFRAME)
	{
		ID3D12GraphicsCommandList_SetPipelineState(CmdList, GpuCull->PsoDepthOpaque);
		ID3D12GraphicsCommandList_ExecuteIndirect(CmdList, GpuCull->CmdSig, GPUCULL_MAX_CANDIDATES, GpuCull->OutputBuffer,
												  GPUCULL_OPAQUE_COMMANDS_OFFSET, GpuCull->OutputBuffer, 0);
		ID3D12GraphicsCommandList_SetPipelineState(CmdList, GpuCull->PsoDepthMasked);
		ID3D12GraphicsCommandList_ExecuteIndirect(CmdList, GpuCull->CmdSig, GPUCULL_MAX_CANDIDATES, GpuCull->OutputBuffer,
												  GPUCULL_MASKED_COMMANDS_OFFSET, GpuCull->OutputBuffer, 4);
	}

	// main pass
	ID3D12GraphicsCommandList_SetPipelineState(CmdList, Renderer->State == ERS_WIREFRAME ? GpuCull->PsoMainWire : GpuCull->PsoMain);
	ID3D12GraphicsCommandList_ExecuteIndirect(CmdList, GpuCull->CmdSig, GPUCULL_MAX_CANDIDATES, GpuCull->OutputBuffer, GPUCULL_OPAQUE_COMMANDS_OFFSET,
											  GpuCull->OutputBuffer, 0);
	ID3D12GraphicsCommandList_ExecuteIndirect(CmdList, GpuCull->CmdSig, GPUCULL_MAX_CANDIDATES, GpuCull->OutputBuffer, GPUCULL_MASKED_COMMANDS_OFFSET,
											  GpuCull->OutputBuffer, 4);
}

VOID
R_GpuCull_Destroy(R_GpuCull *GpuCull)
{
	ID3D12PipelineState_Release(GpuCull->PsoCull);
	ID3D12PipelineState_Release(GpuCull->PsoDepthOpaque);
	ID3D12PipelineState_Release(GpuCull->PsoDepthMasked);
	ID3D12PipelineState_Release(GpuCull->PsoMain);
	ID3D12PipelineState_Release(GpuCull->PsoMainWire);
	ID3D12CommandSignature_Release(GpuCull->CmdSig);
	ID3D12RootSignature_Release(GpuCull->RootSignCull);
	ID3D12RootSignature_Release(GpuCull->RootSignDraw);
	ID3D12Resource_Release(GpuCull->OutputBuffer);
	ID3D12Resource_Release(GpuCull->ZeroBuffer);
	for (UINT Frame = 0; Frame < FRAME_COUNT; ++Frame)
	{
		ID3D12Resource_Release(GpuCull->DrawCandidatesBuffer[Frame]);
	}
	memset(GpuCull, 0, sizeof(R_GpuCull));
}

static VOID
CreateCullPipeline(R_Core *Renderer)
{
	R_GpuCull *GpuCull = &Renderer->GpuCull;

	D3D12_ROOT_PARAMETER Params[NUM_CULL_ROOTPARAMS] = {0};

	Params[CULL_ROOTPARAM_CONSTANTS_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	Params[CULL_ROOTPARAM_CONSTANTS_INDEX].Constants.ShaderRegister = 0;
	Params[CULL_ROOTPARAM_CONSTANTS_INDEX].Constants.Num32BitValues = sizeof(R_CullConstants) / 4;
	Params[CULL_ROOTPARAM_CONSTANTS_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	Params[CULL_ROOTPARAM_DRAWS_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
	Params[CULL_ROOTPARAM_DRAWS_INDEX].Descriptor.ShaderRegister = 0;
	Params[CULL_ROOTPARAM_DRAWS_INDEX].Descriptor.RegisterSpace = 2;
	Params[CULL_ROOTPARAM_DRAWS_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	Params[CULL_ROOTPARAM_OUTPUT_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
	Params[CULL_ROOTPARAM_OUTPUT_INDEX].Descriptor.ShaderRegister = 0;
	Params[CULL_ROOTPARAM_OUTPUT_INDEX].Descriptor.RegisterSpace = 0;
	Params[CULL_ROOTPARAM_OUTPUT_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	CONST D3D12_ROOT_SIGNATURE_DESC RootDesc = {
	  .NumParameters = _countof(Params),
	  .pParameters = Params,
	  .Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE,
	};
	GpuCull->RootSignCull = R_CreateRootSignature(Renderer->Device, &RootDesc);

	WCHAR ShaderPath[MAX_PATH];
	Win32FullPath(L"/shaders/sendai/cull.hlsl", ShaderPath, _countof(ShaderPath));
	ID3DBlob *ComputeShaderBlob = NULL;
	ExitIfFailed(R_CompileShader(ShaderPath, CS_SHADER_INFO, &ComputeShaderBlob));

	CONST D3D12_COMPUTE_PIPELINE_STATE_DESC PsoDesc = {
	  .pRootSignature = GpuCull->RootSignCull,
	  .CS =
		  {
			ID3D10Blob_GetBufferPointer(ComputeShaderBlob),
			ID3D10Blob_GetBufferSize(ComputeShaderBlob),
		  },
	};
	HRESULT hr = ID3D12Device_CreateComputePipelineState(Renderer->Device, &PsoDesc, &IID_ID3D12PipelineState, &GpuCull->PsoCull);
	ExitIfFailed(hr);
}

static VOID
CreateDrawRootSignature(R_Core *Renderer)
{
	R_GpuCull *GpuCull = &Renderer->GpuCull;

	D3D12_ROOT_PARAMETER Params[NUM_DRAW_ROOTPARAMS] = {0};

	Params[DRAW_ROOTPARAM_FRAMEDATA_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	Params[DRAW_ROOTPARAM_FRAMEDATA_INDEX].Constants.ShaderRegister = 0;
	Params[DRAW_ROOTPARAM_FRAMEDATA_INDEX].Constants.Num32BitValues = 16;
	Params[DRAW_ROOTPARAM_FRAMEDATA_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

	Params[DRAW_ROOTPARAM_DRAWID_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	Params[DRAW_ROOTPARAM_DRAWID_INDEX].Constants.ShaderRegister = 1;
	Params[DRAW_ROOTPARAM_DRAWID_INDEX].Constants.Num32BitValues = 1;
	Params[DRAW_ROOTPARAM_DRAWID_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	Params[DRAW_ROOTPARAM_SCENEDATA_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	Params[DRAW_ROOTPARAM_SCENEDATA_INDEX].Descriptor.ShaderRegister = 2;
	Params[DRAW_ROOTPARAM_SCENEDATA_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	CONST D3D12_DESCRIPTOR_RANGE TexturesRange = {
	  .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
	  .NumDescriptors = PBR_N_TEXTURES_DESCRIPTORS,
	  .BaseShaderRegister = 0,
	  .RegisterSpace = 1,
	  .OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND,
	};
	Params[DRAW_ROOTPARAM_TEXTURES_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	Params[DRAW_ROOTPARAM_TEXTURES_INDEX].DescriptorTable.NumDescriptorRanges = 1;
	Params[DRAW_ROOTPARAM_TEXTURES_INDEX].DescriptorTable.pDescriptorRanges = &TexturesRange;
	Params[DRAW_ROOTPARAM_TEXTURES_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	CONST D3D12_DESCRIPTOR_RANGE IrradianceRange = {
	  .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
	  .NumDescriptors = 1,
	  .BaseShaderRegister = 0,
	  .RegisterSpace = 0,
	  .OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND,
	};
	Params[DRAW_ROOTPARAM_IRRADIANCE_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	Params[DRAW_ROOTPARAM_IRRADIANCE_INDEX].DescriptorTable.NumDescriptorRanges = 1;
	Params[DRAW_ROOTPARAM_IRRADIANCE_INDEX].DescriptorTable.pDescriptorRanges = &IrradianceRange;
	Params[DRAW_ROOTPARAM_IRRADIANCE_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	Params[DRAW_ROOTPARAM_DRAWS_INDEX].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
	Params[DRAW_ROOTPARAM_DRAWS_INDEX].Descriptor.ShaderRegister = 0;
	Params[DRAW_ROOTPARAM_DRAWS_INDEX].Descriptor.RegisterSpace = 2;
	Params[DRAW_ROOTPARAM_DRAWS_INDEX].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	CONST D3D12_STATIC_SAMPLER_DESC Sampler = {
	  .Filter = D3D12_FILTER_ANISOTROPIC,
	  .AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP,
	  .AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP,
	  .AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP,
	  .MipLODBias = 0.0f,
	  .MaxAnisotropy = 16,
	  .ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER,
	  .BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK,
	  .MinLOD = 0.0f,
	  .MaxLOD = D3D12_FLOAT32_MAX,
	  .ShaderRegister = 0,
	  .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
	};

	CONST D3D12_ROOT_SIGNATURE_DESC RootDesc = {
	  .NumParameters = _countof(Params),
	  .pParameters = Params,
	  .NumStaticSamplers = 1,
	  .pStaticSamplers = &Sampler,
	  .Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT,
	};
	GpuCull->RootSignDraw = R_CreateRootSignature(Renderer->Device, &RootDesc);
}

static VOID
CreateCommandSignature(R_Core *Renderer)
{
	R_GpuCull *GpuCull = &Renderer->GpuCull;

	D3D12_INDIRECT_ARGUMENT_DESC Args[2] = {0};

	Args[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
	Args[0].Constant.RootParameterIndex = DRAW_ROOTPARAM_DRAWID_INDEX;
	Args[0].Constant.DestOffsetIn32BitValues = 0;
	Args[0].Constant.Num32BitValuesToSet = 1;

	Args[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;

	CONST D3D12_COMMAND_SIGNATURE_DESC Desc = {
	  .ByteStride = GPUCULL_COMMAND_STRIDE,
	  .NumArgumentDescs = _countof(Args),
	  .pArgumentDescs = Args,
	};
	HRESULT hr = ID3D12Device_CreateCommandSignature(Renderer->Device, &Desc, GpuCull->RootSignDraw, &IID_ID3D12CommandSignature, &GpuCull->CmdSig);
	ExitIfFailed(hr);
}

static VOID
CreateDrawPipelines(R_Core *Renderer)
{
	WCHAR Path[MAX_PATH];
	Win32FullPath(L"/shaders/sendai/pbr.hlsl", Path, _countof(Path));
	ID3DBlob *MainVS = NULL;
	ExitIfFailed(R_CompileShader(Path, VS_SHADER_INFO, &MainVS));
	ID3DBlob *MainPS = NULL;
	ExitIfFailed(R_CompileShader(Path, PS_SHADER_INFO, &MainPS));

	Win32FullPath(L"/shaders/sendai/depth.hlsl", Path, _countof(Path));
	ID3DBlob *DepthVS = NULL;
	ExitIfFailed(R_CompileShader(Path, VS_SHADER_INFO, &DepthVS));
	ID3DBlob *DepthPS = NULL;
	ExitIfFailed(R_CompileShader(Path, PS_SHADER_INFO, &DepthPS));

	R_GpuCull *CONST GpuCull = &Renderer->GpuCull;
	CONST D3D12_INPUT_ELEMENT_DESC MainLayout[] = {
	  VERTEX_POSITION_FLOAT3, VERTEX_NORMAL_FLOAT3, VERTEX_TANGENT_FLOAT4, VERTEX_TEXCOORD0_FLOAT2, VERTEX_TEXCOORD1_FLOAT2,
	};

	D3D12_GRAPHICS_PIPELINE_STATE_DESC Pso = {
	  .pRootSignature = GpuCull->RootSignDraw,
	  .InputLayout = {MainLayout, _countof(MainLayout)},
	  .VS =
		  {
			ID3D10Blob_GetBufferPointer(MainVS),
			ID3D10Blob_GetBufferSize(MainVS),
		  },
	  .PS =
		  {
			ID3D10Blob_GetBufferPointer(MainPS),
			ID3D10Blob_GetBufferSize(MainPS),
		  },
	  .RasterizerState = CD3DX12_DEFAULT_RASTERIZER_DESC(),
	  .BlendState = CD3DX12_DEFAULT_BLEND_DESC(),
	  .DepthStencilState = CD3DX12_DEFAULT_DEPTH_STENCIL_DESC(),
	  .DSVFormat = DXGI_FORMAT_D32_FLOAT,
	  .SampleMask = UINT_MAX,
	  .PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
	  .NumRenderTargets = 1,
	  .RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM,
	  .SampleDesc.Count = 1,
	};
	Pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
	HRESULT hr = ID3D12Device_CreateGraphicsPipelineState(Renderer->Device, &Pso, &IID_ID3D12PipelineState, &GpuCull->PsoMain);
	ExitIfFailed(hr);

	Pso.RasterizerState.FillMode = D3D12_FILL_MODE_WIREFRAME;
	Pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
	hr = ID3D12Device_CreateGraphicsPipelineState(Renderer->Device, &Pso, &IID_ID3D12PipelineState, &GpuCull->PsoMainWire);
	ExitIfFailed(hr);

	CONST D3D12_INPUT_ELEMENT_DESC DepthLayout[] = {
	  {
		"POSITION",
		0,
		DXGI_FORMAT_R32G32B32_FLOAT,
		0,
		offsetof(R_Vertex, Position),
		D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,
		0,
	  },
	  {
		"TEXCOORD",
		0,
		DXGI_FORMAT_R32G32_FLOAT,
		0,
		offsetof(R_Vertex, UV0),
		D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,
		0,
	  },
	};

	D3D12_GRAPHICS_PIPELINE_STATE_DESC DepthPso = {
	  .pRootSignature = GpuCull->RootSignDraw,
	  .InputLayout = {DepthLayout, _countof(DepthLayout)},
	  .VS =
		  {
			ID3D10Blob_GetBufferPointer(DepthVS),
			ID3D10Blob_GetBufferSize(DepthVS),
		  },
	  .RasterizerState = CD3DX12_DEFAULT_RASTERIZER_DESC(),
	  .BlendState = CD3DX12_DEFAULT_BLEND_DESC(),
	  .DepthStencilState = CD3DX12_DEFAULT_DEPTH_STENCIL_DESC(),
	  .DSVFormat = DXGI_FORMAT_D32_FLOAT,
	  .SampleMask = UINT_MAX,
	  .PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
	  .NumRenderTargets = 1,
	  .RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM,
	  .SampleDesc.Count = 1,
	};
	DepthPso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
	DepthPso.RasterizerState.DepthBias = 64;
	DepthPso.RasterizerState.SlopeScaledDepthBias = 1.0f;
	DepthPso.RasterizerState.DepthBiasClamp = 0.0f;

	hr = ID3D12Device_CreateGraphicsPipelineState(Renderer->Device, &DepthPso, &IID_ID3D12PipelineState, &GpuCull->PsoDepthOpaque);
	ExitIfFailed(hr);

	DepthPso.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(DepthPS);
	DepthPso.PS.BytecodeLength = ID3D10Blob_GetBufferSize(DepthPS);
	hr = ID3D12Device_CreateGraphicsPipelineState(Renderer->Device, &DepthPso, &IID_ID3D12PipelineState, &GpuCull->PsoDepthMasked);
	ExitIfFailed(hr);
}

// Gribb-Hartmann method (see notes/gribb_hartmann.png)
static VOID XM_CALLCONV
ExtractFrustumPlanes(FXMMATRIX View, CXMMATRIX Proj, XMFLOAT4 OutPlanesWorldSpace[6])
{
	CONST XMMATRIX ViewProj = XMMatrixMultiply(View, Proj);
	XMFLOAT4X4 ViewProjFloats;
	XM_STORE_FLOAT4X4(&ViewProjFloats, ViewProj);

	FLOAT PlaneEquationsWorld[6][4];
	for (INT i = 0; i < 4; ++i)
	{
		PlaneEquationsWorld[0][i] = ViewProjFloats.m[i][3] + ViewProjFloats.m[i][0]; // left   (w' + x' = 0)
		PlaneEquationsWorld[1][i] = ViewProjFloats.m[i][3] - ViewProjFloats.m[i][0]; // right  (w' - x' = 0)
		PlaneEquationsWorld[2][i] = ViewProjFloats.m[i][3] + ViewProjFloats.m[i][1]; // bottom (w' + y' = 0)
		PlaneEquationsWorld[3][i] = ViewProjFloats.m[i][3] - ViewProjFloats.m[i][1]; // top    (w' - y' = 0)
		PlaneEquationsWorld[4][i] = ViewProjFloats.m[i][2];							 // near   (z' = 0)
		PlaneEquationsWorld[5][i] = ViewProjFloats.m[i][3] - ViewProjFloats.m[i][2]; // far    (w' - z' = 0)
	}

	// nomalize the planes
	for (INT PlaneIndex = 0; PlaneIndex < 6; ++PlaneIndex)
	{
		CONST FLOAT NormalLength =
			VEC3_LEN(PlaneEquationsWorld[PlaneIndex][0], PlaneEquationsWorld[PlaneIndex][1], PlaneEquationsWorld[PlaneIndex][2]);
		CONST FLOAT InverseLength = NormalLength > 0.0f ? 1.0f / NormalLength : 1.0f;
		OutPlanesWorldSpace[PlaneIndex] = (XMFLOAT4){
		  PlaneEquationsWorld[PlaneIndex][0] * InverseLength,
		  PlaneEquationsWorld[PlaneIndex][1] * InverseLength,
		  PlaneEquationsWorld[PlaneIndex][2] * InverseLength,
		  PlaneEquationsWorld[PlaneIndex][3] * InverseLength,
		};
	}
}

static UINT
SetDrawCandidates(R_Core *CONST Renderer, CONST S_Scene *CONST Scene)
{
	R_GpuCull *GpuCull = &Renderer->GpuCull;
	R_DrawData *DrawCandidatesMapped = GpuCull->DrawCandidatesMapped[Renderer->FrameIndex];
	UINT CandidatesCount = 0;

	for (SIZE_T ModelIndex = 0; ModelIndex < Scene->ModelsCount; ++ModelIndex)
	{
		CONST R_Model *CONST Model = &Scene->Models[ModelIndex];
		if (!Model->Visible)
		{
			continue;
		}

		CONST XMMATRIX ModelToWorld = R_ModelToWorld(Model);

		for (SIZE_T NodeIndex = 0; NodeIndex < Model->NodesCount; ++NodeIndex)
		{
			CONST R_Node *CONST Node = &Model->Nodes[NodeIndex];
			if (!Node->Mesh || Node->Mesh->OpaquePrimitivesCount == 0)
			{
				continue;
			}

			R_DrawData DrawCandidate;
			memset(&DrawCandidate, 0, sizeof(DrawCandidate));

			CONST XMMATRIX NodeToModel = XMLoadFloat4x4(&Node->ModelMatrix);
			DrawCandidate.World = XM_MAT_MULT(NodeToModel, ModelToWorld);

			XMFLOAT4X4 WorldFloat;
			XM_STORE_FLOAT4X4(&WorldFloat, DrawCandidate.World);
			DrawCandidate.Normal = R_NormalMatrix(&WorldFloat);

			for (SIZE_T PrimitiveIndex = 0; PrimitiveIndex < Node->Mesh->OpaquePrimitivesCount; ++PrimitiveIndex)
			{
				DrawCandidate.BaseVertex = 0;

				CONST R_Primitive *Primitive = &Node->Mesh->OpaquePrimitives[PrimitiveIndex];
				DrawCandidate.Material = Primitive->ConstantBuffer;
				R_MeshChunk *Chunks = Primitive->Chunks;
				UINT ChunkCount = Primitive->ChunksCount;

				R_MeshChunk Whole = WHOLE_PRIMITIVE;
				if (!Chunks || ChunkCount == 0)
				{
					Whole.IndexCount = Primitive->IndexCount;
					Chunks = &Whole;
					ChunkCount = 1;
				}

				for (UINT ChunkIndex = 0; ChunkIndex < ChunkCount; ++ChunkIndex)
				{
					if (CandidatesCount >= GPUCULL_MAX_CANDIDATES)
					{
						assert(!"GPUCULL_MAX_DRAWS exceeded: raise it or use bigger chunks");
						return CandidatesCount;
					}

					CONST R_MeshChunk *Chunk = &Chunks[ChunkIndex];
					DrawCandidate.StartIndex = Primitive->StartIndex + Chunk->FirstIndex;
					DrawCandidate.IndexCount = Chunk->IndexCount;
					DrawCandidate.AabbCenter = (XMFLOAT3){Chunk->Center[0], Chunk->Center[1], Chunk->Center[2]};
					DrawCandidate.AabbExtents = (XMFLOAT3){Chunk->Extents[0], Chunk->Extents[1], Chunk->Extents[2]};

					memcpy(&DrawCandidatesMapped[CandidatesCount], &DrawCandidate, sizeof(R_DrawData));
					++CandidatesCount;
				}
			}
		}
	}

	return CandidatesCount;
}
