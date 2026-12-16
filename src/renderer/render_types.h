#pragma once

#include "DirectXMathC.h"
#include "mesh_chunk.h"

#define FRAME_COUNT 2

typedef struct R_Vertex
{
	XMFLOAT3 Position;
	XMFLOAT3 Normal;
	XMFLOAT4 Tangent;
	XMFLOAT2 UV0;
	XMFLOAT2 UV1;
} R_Vertex;

typedef struct R_PBRConstantBuffer
{
	XMFLOAT4 BaseColorFactor;

	FLOAT MetallicFactor;
	FLOAT RoughnessFactor;
	XMFLOAT2 Padding0;

	XMFLOAT3 EmissiveFactor;
	FLOAT Padding1;

	XMFLOAT2 UVOffset;
	XMFLOAT2 UVScale;
	FLOAT UVRotation;

	UINT32 AlbedoTextureIndex;
	UINT32 NormalTextureIndex;
	UINT32 MetalRoughTextureIndex;
	UINT32 OcclusionTextureIndex;
	UINT32 EmissiveTextureIndex;
	FLOAT AlphaCutoff;
} R_PBRConstantBuffer;

#define NUM_32BITS_PBR_VALUES (sizeof(R_PBRConstantBuffer) / 4)

typedef struct R_Light
{
	XMFLOAT3 LightPosition;
	FLOAT Padding0;
	XMFLOAT3 LightColor;
	FLOAT Padding1;
} R_Light;

typedef struct R_SceneData
{
	R_Light Lights[7];

	XMFLOAT3 CameraPosition;
	UINT NumActiveLights;
} R_SceneData;

typedef struct R_MVP
{
	XMMATRIX Model;
	XMMATRIX View;
	XMMATRIX Proj;
} R_MVP;

typedef struct R_MeshConstants
{
	R_MVP MVP;
	XMMATRIX Normal;
	XMMATRIX Mvp;
} R_MeshConstants;

typedef struct R_LightBillboardConstants
{
	R_MVP MVP;
	XMFLOAT3 Tint;
} R_LightBillboardConstants;

typedef struct R_Texture
{
	INT Width;
	INT Height;
	INT Channels;
	PCSTR Name;
	SIZE_T Size;

	VOID *MipPixels[D3D12_REQ_MIP_LEVELS];
	UINT MipLevels;

	DXGI_FORMAT Format;
} R_Texture;

typedef struct R_Primitive
{
	UINT StartIndex;
	UINT IndexCount;

	R_PBRConstantBuffer ConstantBuffer;
	R_MeshChunk *Chunks;
	UINT ChunksCount;
} R_Primitive;

typedef struct R_Mesh
{
	R_Primitive *OpaquePrimitives;
	SIZE_T OpaquePrimitivesCount;

	R_Primitive *BlendedPrimitives;
	SIZE_T BlendedPrimitivesCount;
} R_Mesh;

typedef struct R_Node
{
	R_Mesh *Mesh;

	// RH and Row-Major
	XMFLOAT4X4 ModelMatrix;
} R_Node;

typedef struct R_Model
{
	PSTR Name;

	R_Node *Nodes;
	SIZE_T NodesCount;

	XMFLOAT3 Position;
	XMFLOAT3 Rotation;
	XMFLOAT3 Scale;

	R_Texture *Images;
	SIZE_T ImagesCount;

	BOOL Visible;
} R_Model;

typedef struct DrawItem
{
	CONST R_Node *Node;
	UINT64 CbOffset; // offset of this node's R_MeshConstants in MeshDataUploadBuffer
	FLOAT SquaredDistFromCameraToNodeOrigin;
} DrawItem;