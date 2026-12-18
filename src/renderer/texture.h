#pragma once

typedef struct R_Core R_Core;
typedef struct R_Texture R_Texture;
typedef struct R_Primitive R_Primitive;
typedef struct S_Scene S_Scene;

typedef struct GPUTexture
{
	ID3D12Resource *GpuTexture;
	UINT HeapIndex;
} GPUTexture;

typedef struct TextureLookup
{
	PCSTR key;
	GPUTexture Texture;
} TextureLookup;

VOID R_CreateCustomTexture(PCWSTR Path, R_Core *Renderer);
VOID R_CreateUITexture(PCWSTR Path, R_Core *Renderer, UINT nkSlotIndex);
GPUTexture R_CreateHDRTexture(PCWSTR Path, R_Core *Renderer);

UINT64 R_SuballocateTextureUpload(R_Core *Renderer, UINT64 Size);
UINT32 R_GetTextureIndex(R_Core *CONST Renderer, CONST R_Texture *CONST Texture);

UINT R_CalculateMipLevels(INT Width, INT Height);
VOID R_GenerateMips(R_Model *Model, M_Arena *UploadArena);

GPUTexture R_UploadTextureFromDDSFile(R_Core *CONST Renderer, CONST PWSTR FileName, CONST PSTR NameKey);
