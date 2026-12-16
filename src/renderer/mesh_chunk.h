#pragma once

typedef struct M_Arena M_Arena;

// a contiguous slice of a primitive's index buffer, plus a bounding box around the triangles in that slice
typedef struct R_MeshChunk
{
	UINT FirstIndex;
	UINT IndexCount;
	FLOAT Center[3]; // local space
	FLOAT Extents[3];
} R_MeshChunk;

// reorders Indices in place and returns the chunk list. call this before uploading the indices 
_Success_(return)
BOOL R_BuildChunks(_In_ CONST UINT8 *CONST pFirstPosition,
				   _In_ CONST SIZE_T PositionStride,
				   _Inout_updates_bytes_(IndexCount * IndexSize) VOID *CONST Indices,
				   _In_ CONST SIZE_T IndexCount,
				   _In_range_(sizeof(UINT16), sizeof(UINT32)) CONST UINT IndexSize,
				   _Outptr_result_buffer_(*OutChunkCount) R_MeshChunk **OutChunks,
				   _Out_ UINT *CONST OutChunkCount,
				   _In_ M_Arena *CONST Arena);