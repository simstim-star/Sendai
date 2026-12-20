#include "core/pch.h"

#include "mesh_chunk.h"
#include <core/memory.h>

#define MAX_TRIANGLES_PER_CHUNK 8192

// every leaf comes from halving a range larger than MAX_TRIANGLES_PER_CHUNK, so a split leaf has
// at least MAX/2 triangles. the only way for it to have less triangles is if it didn't need to be
// split (ie. #triangles < MAX_TRIANGLES_PER_CHUNK) and we deal with it in the code below
#define MIN_TRIANGLES_PER_SPLIT_LEAF (MAX_TRIANGLES_PER_CHUNK / 2)

typedef struct MeshChunk
{
	FLOAT Centroid[3];
	UINT32 OriginalIndices[3];
} MeshChunk;

typedef struct IndiciesRange
{
	ptrdiff_t Begin; // inclusive
	ptrdiff_t End;	 // exclusive
} IndiciesRange;

inline static VOID SetIndex(VOID *Indices, UINT IndexSize, SIZE_T i, UINT32 Value);
inline static CONST FLOAT *PositionAt(CONST UINT8 *VertexData, SIZE_T Stride, UINT32 Index);
inline static VOID PartitionAroundTargetByAxis(MeshChunk *Chunks, ptrdiff_t Lo, ptrdiff_t Hi, ptrdiff_t N, INT Axis);

BOOL
R_BuildChunks(CONST UINT8 *CONST pFirstPosition,
			  CONST SIZE_T PositionStride,
			  VOID *CONST Indices,
			  CONST SIZE_T IndexCount,
			  CONST UINT IndexSize,
			  R_MeshChunk **OutChunks,
			  UINT *CONST OutChunkCount,
			  M_Arena *CONST Arena)
{
	*OutChunks = NULL;
	*OutChunkCount = 0;

	if (!pFirstPosition || !Indices || IndexCount < 3 || (IndexSize != 2 && IndexSize != 4))
	{
		return FALSE;
	}

	CONST SIZE_T TrianglesCount = IndexCount / 3;

	MeshChunk *Triangles = M_ArenaAlloc(Arena, TrianglesCount * sizeof(MeshChunk));
	if (!Triangles)
	{
		return FALSE;
	}

	for (SIZE_T IthTriangle = 0; IthTriangle < TrianglesCount; ++IthTriangle)
	{
		FLOAT VerticesPositionsSum[3] = {0.0f, 0.0f, 0.0f};
		for (INT IthTriangleVertex = 0; IthTriangleVertex < 3; ++IthTriangleVertex)
		{
			CONST SIZE_T IthIndex = IthTriangle * 3 + IthTriangleVertex;
			CONST UINT32 Index = (IndexSize == 2) ? (UINT32)((CONST UINT16 *)Indices)[IthIndex] : ((CONST UINT32 *)Indices)[IthIndex];
			Triangles[IthTriangle].OriginalIndices[IthTriangleVertex] = Index;
			CONST FLOAT *VertexPosition = PositionAt(pFirstPosition, PositionStride, Index);
			VerticesPositionsSum[0] += VertexPosition[0];
			VerticesPositionsSum[1] += VertexPosition[1];
			VerticesPositionsSum[2] += VertexPosition[2];
		}
		Triangles[IthTriangle].Centroid[0] = VerticesPositionsSum[0] * (1.0f / 3.0f);
		Triangles[IthTriangle].Centroid[1] = VerticesPositionsSum[1] * (1.0f / 3.0f);
		Triangles[IthTriangle].Centroid[2] = VerticesPositionsSum[2] * (1.0f / 3.0f);
	}

	// ChunkCapacity = upper bound on the number of leaves, so the array never needs to grow
	// - the leaves partition TrianglesCount triangles and each has at least MIN_TRIANGLES_PER_SPLIT_LEAF
	//   of them, so leaves <= TrianglesCount / MIN_TRIANGLES_PER_SPLIT_LEAF
	// - the + 1 covers meshes below that size (MIN_TRIANGLES_PER_SPLIT_LEAF > TrianglesCount), which are a single leaf
	//   that didn't need to be divided
	CONST UINT ChunkCapacity = (UINT)(TrianglesCount / MIN_TRIANGLES_PER_SPLIT_LEAF) + 1;
	UINT UsedCapacity = 0;
	R_MeshChunk *Chunks = M_ArenaAlloc(Arena, ChunkCapacity * sizeof(R_MeshChunk));
	if (!Chunks)
	{
		return FALSE;
	}

	IndiciesRange Stack[128];
	Stack[0] = (IndiciesRange){0, (ptrdiff_t)TrianglesCount};
	INT StackIndex = 1;
	SIZE_T IndexEndChunk = 0;

	while (StackIndex > 0)
	{
		CONST IndiciesRange CurrentRange = Stack[--StackIndex];
		CONST ptrdiff_t RangeSize = CurrentRange.End - CurrentRange.Begin;

		// if we have more than the chunk capacity in the range, we will partition Triangles into two halves:
		// the half "below" midpoint in the longest axis of the paralelepiped that contains the centroids
		// and the half "above" midpoint
		if (RangeSize > MAX_TRIANGLES_PER_CHUNK)
		{
			FLOAT CentroidMin[3] = {Triangles[CurrentRange.Begin].Centroid[0], Triangles[CurrentRange.Begin].Centroid[1],
									Triangles[CurrentRange.Begin].Centroid[2]};
			FLOAT CentroidMax[3] = {CentroidMin[0], CentroidMin[1], CentroidMin[2]};
			for (ptrdiff_t i = CurrentRange.Begin + 1; i < CurrentRange.End; ++i)
			{
				for (INT IthCentroidVertex = 0; IthCentroidVertex < 3; ++IthCentroidVertex)
				{
					CentroidMin[IthCentroidVertex] = fminf(CentroidMin[IthCentroidVertex], Triangles[i].Centroid[IthCentroidVertex]);
					CentroidMax[IthCentroidVertex] = fmaxf(CentroidMax[IthCentroidVertex], Triangles[i].Centroid[IthCentroidVertex]);
				}
			}
			INT LongestParalelepipedAxis = 0;
			if (CentroidMax[1] - CentroidMin[1] > CentroidMax[LongestParalelepipedAxis] - CentroidMin[LongestParalelepipedAxis])
			{
				LongestParalelepipedAxis = 1;
			}
			if (CentroidMax[2] - CentroidMin[2] > CentroidMax[LongestParalelepipedAxis] - CentroidMin[LongestParalelepipedAxis])
			{
				LongestParalelepipedAxis = 2;
			}

			CONST ptrdiff_t MidRangeIndex = CurrentRange.Begin + RangeSize / 2;
			PartitionAroundTargetByAxis(Triangles, CurrentRange.Begin, CurrentRange.End - 1, MidRangeIndex, LongestParalelepipedAxis);

			Stack[StackIndex++] = (IndiciesRange){MidRangeIndex, CurrentRange.End};
			Stack[StackIndex++] = (IndiciesRange){CurrentRange.Begin, MidRangeIndex};
			continue;
		}

		// with Triangles properly partitioned, we can build the Chunks and reorder indices easily
		// we just navigate on the range to gather info about center and the extent of the partition
		FLOAT MinTriangleVertexPosition[3] = {1.0e30f, 1.0e30f, 1.0e30f};
		FLOAT MaxTriangleVertexPosition[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
		CONST SIZE_T IndexStartChunk = IndexEndChunk;
		for (ptrdiff_t Index = CurrentRange.Begin; Index < CurrentRange.End; ++Index)
		{
			for (INT Vertex = 0; Vertex < 3; ++Vertex)
			{
				CONST FLOAT *TriangleVertexPosition = PositionAt(pFirstPosition, PositionStride, Triangles[Index].OriginalIndices[Vertex]);
				for (INT Axis = 0; Axis < 3; ++Axis)
				{
					MinTriangleVertexPosition[Axis] = fminf(MinTriangleVertexPosition[Axis], TriangleVertexPosition[Axis]);
					MaxTriangleVertexPosition[Axis] = fmaxf(MaxTriangleVertexPosition[Axis], TriangleVertexPosition[Axis]);
				}
				SetIndex(Indices, IndexSize, IndexEndChunk, Triangles[Index].OriginalIndices[Vertex]);
				IndexEndChunk++;
			}
		}

		R_MeshChunk *Chunk = &Chunks[UsedCapacity++];
		Chunk->FirstIndex = (UINT)IndexStartChunk;
		Chunk->IndexCount = (UINT)(IndexEndChunk - IndexStartChunk);
		for (INT Axis = 0; Axis < 3; ++Axis)
		{
			Chunk->Center[Axis] = 0.5f * (MinTriangleVertexPosition[Axis] + MaxTriangleVertexPosition[Axis]);
			Chunk->Extents[Axis] = 0.5f * (MaxTriangleVertexPosition[Axis] - MinTriangleVertexPosition[Axis]);
		}
	}

	*OutChunks = Chunks;
	*OutChunkCount = UsedCapacity;
	return TRUE;
}

VOID
SetIndex(VOID *Indices, UINT IndexSize, SIZE_T i, UINT32 Value)
{
	if (IndexSize == 2)
	{
		((UINT16 *)Indices)[i] = (UINT16)Value;
	}
	else
	{
		((UINT32 *)Indices)[i] = Value;
	}
}

CONST FLOAT *
PositionAt(CONST UINT8 *VertexData, SIZE_T Stride, UINT32 Index)
{
	return (CONST FLOAT *)(VertexData + (SIZE_T)Index * Stride);
}

// quickselect: after the call, Chunks[Target] holds the Chunk that would be there if [Lo, Hi] were sorted by axis
VOID
PartitionAroundTargetByAxis(MeshChunk *Chunks, ptrdiff_t Lo, ptrdiff_t Hi, ptrdiff_t Target, INT Axis)
{
	while (Lo < Hi)
	{
		CONST FLOAT PivotValue = Chunks[Lo + (Hi - Lo) / 2].Centroid[Axis];
		ptrdiff_t i = Lo;
		ptrdiff_t j = Hi;
		while (i <= j)
		{
			while (Chunks[i].Centroid[Axis] < PivotValue)
			{
				++i;
			}
			while (Chunks[j].Centroid[Axis] > PivotValue)
			{
				--j;
			}
			if (i <= j)
			{
				MeshChunk Tmp = Chunks[i];
				Chunks[i] = Chunks[j];
				Chunks[j] = Tmp;
				++i;
				--j;
			}
		}

		if (Target <= j)
		{
			Hi = j;
		}
		else if (Target >= i)
		{
			Lo = i;
		}
		else
		{
			return;
		}
	}
}