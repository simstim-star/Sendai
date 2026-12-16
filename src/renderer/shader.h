#pragma once

typedef struct R_Core R_Core;
typedef struct ID3D12Device ID3D12Device;
typedef struct ID3D12RootSignature ID3D12RootSignature;

typedef struct R_ShaderInfo
{
	LPCSTR Entrypoint;
	LPCSTR Target;
} R_ShaderInfo;

extern CONST R_ShaderInfo VS_SHADER_INFO;
extern CONST R_ShaderInfo VSDepth_SHADER_INFO;
extern CONST R_ShaderInfo PS_SHADER_INFO;
extern CONST R_ShaderInfo PSDepth_SHADER_INFO;
extern CONST R_ShaderInfo CS_SHADER_INFO;

extern CONST D3D12_INPUT_ELEMENT_DESC VERTEX_POSITION_FLOAT3;
extern CONST D3D12_INPUT_ELEMENT_DESC VERTEX_NORMAL_FLOAT3;
extern CONST D3D12_INPUT_ELEMENT_DESC VERTEX_TANGENT_FLOAT4;
extern CONST D3D12_INPUT_ELEMENT_DESC VERTEX_TEXCOORD0_FLOAT2;
extern CONST D3D12_INPUT_ELEMENT_DESC VERTEX_TEXCOORD1_FLOAT2;

ID3D12RootSignature *R_CreateRootSignature(ID3D12Device *CONST Device, CONST D3D12_ROOT_SIGNATURE_DESC *CONST Desc);
HRESULT R_CompileShader(PCWSTR FilePath, R_ShaderInfo ShaderInfo, ID3DBlob **Blob);
VOID R_CreateBlendPipelineState(R_Core *Renderer);
VOID R_CreateBillboardPipelineState(R_Core *Renderer);
VOID R_CreateGridPipelineState(R_Core *Renderer);
VOID R_CreateCubemapPipelineState(R_Core *Renderer);
VOID R_CreateIrradiancePipelineState(R_Core *Renderer);
VOID R_CreateSkyboxPipelineState(R_Core *Renderer);
XMMATRIX R_NormalMatrix(XMFLOAT4X4 *Model);
XMMATRIX R_ModelToWorld(CONST R_Model *CONST Model);