#pragma once

#include "assets/gltf.h"
#include "core/scene.h"
#include "cubemap.h"
#include "gpu_cull.h"
#include "render_types.h"

typedef struct R_Camera R_Camera;
typedef struct R_Primitive R_Primitive;
typedef struct R_Texture R_Texture;
typedef struct TextureLookup TextureLookup;
typedef struct R_Cubemap R_Cubemap;

typedef enum ERenderState
{
	ERS_OPAQUE = 0,
	ERS_BLEND,
	ERS_DEPTH,		  // depth only, no PS
	ERS_DEPTH_MASKED, // depth only, light PS that samples alpha and discards
	ERS_WIREFRAME,
	ERS_BILLBOARD,
	ERS_GRID,
	ERS_CUBEMAP,
	ERS_IRRADIANCE,
	ERS_SKYBOX,
	ERS_N_RENDER_STATES
} ERenderState;

typedef struct R_UploadBuffer
{
	ID3D12Resource *Buffer;
	UINT8 *BaseMappedPtr;
	UINT64 Size;
	UINT64 CurrentOffset;
} R_UploadBuffer;

typedef struct R_Core
{
	HWND hWnd;
	UINT Width;
	UINT Height;
	FLOAT AspectRatio;

	IDXGIAdapter3 *Adapter;

	D3D12_VIEWPORT Viewport;
	D3D12_RECT ScissorRect;

	ID3D12Device *Device;
	IDXGISwapChain3 *SwapChain;
	ID3D12DescriptorHeap *RtvDescriptorHeap;

	ID3D12Resource *RtvBuffers[FRAME_COUNT];
	D3D12_CPU_DESCRIPTOR_HANDLE RtvHandles[FRAME_COUNT];
	UINT RtvIndex;

	ID3D12DescriptorHeap *TexturesHeap;
	UINT TexturesCount;
	R_UploadBuffer TextureUploadBuffer;
	TextureLookup *Textures;

	ID3D12RootSignature *RootSignPBR;
	ID3D12RootSignature *RootSignBillboard;
	ID3D12RootSignature *RootSignGrid;
	ID3D12RootSignature *RootSignCubemap;
	ID3D12RootSignature *RootSignIrradiance;
	ID3D12RootSignature *RootSignSkybox;

	ID3D12Resource *DepthStencil;
	ID3D12DescriptorHeap *DepthStencilHeap;

	ID3D12CommandQueue *CommandQueue;
	ID3D12CommandAllocator *CommandAllocators[FRAME_COUNT];
	ID3D12GraphicsCommandList *CommandList;
	ID3D12CommandAllocator *UploadCommandAllocator;
	ID3D12GraphicsCommandList *UploadCommandList;

	ERenderState State;
	BOOL bDrawGrid;
	BOOL bDepthPrepass;
	ID3D12PipelineState *PipelineState[ERS_N_RENDER_STATES];

	UINT DescriptorHandleIncrementSize[D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES];

	R_GpuCull GpuCull;

	/*****************************
		Synchronization objects
	*****************************/

	UINT FrameIndex;
	UINT64 FenceValue;
	UINT64 FrameFenceValues[FRAME_COUNT];
	HANDLE FenceEvent;
	ID3D12Fence *Fence;

	/*****************************
		Resources
	*****************************/
	ID3D12Resource *VertexBufferDefault;
	ID3D12Resource *IndexBufferDefault;
	ID3D12Resource *UploadBuffer;
	UINT8 *UploadBufferCpuAddress;

	UINT8 *MeshDataUploadBufferCpuAddress;
	ID3D12Resource *MeshDataUploadBuffer;
	UINT64 MeshDataOffset;

	UINT8 *SceneDataUploadBufferCpuAddress;
	ID3D12Resource *SceneDataUploadBuffer;
	UINT64 SceneDataOffset;

	D3D12_GPU_VIRTUAL_ADDRESS BillboardBufferLocation;
	D3D12_GPU_VIRTUAL_ADDRESS GridBufferLocation;

	UINT64 CurrentUploadBufferOffset;
	UINT64 CurrentVertexBufferOffset;
	UINT64 CurrentIndexBufferOffset;

	R_Cubemap Cubemap;
	R_Cubemap IrradianceMap;

	DrawItem *BlendedItems;
} R_Core;

VOID R_Init(R_Core *CONST Renderer, HWND hWnd);
VOID R_Destroy(R_Core *Renderer);
VOID R_Draw(R_Core *CONST Renderer, CONST S_Scene *CONST Scene, CONST R_Camera *CONST Camera);
VOID R_SwapchainResize(R_Core *CONST Renderer, CONST INT Width, CONST INT Height);

VOID CmdList_SubmitAndWait(R_Core *CONST Renderer, ID3D12GraphicsCommandList *CONST CommandList, ID3D12CommandAllocator *CONST CommandAllocator);