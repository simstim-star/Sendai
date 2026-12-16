#pragma once

inline static VOID
CmdList_RegisterTransition(ID3D12GraphicsCommandList *CommandList,
						   const ID3D12Resource *const Resource,
						   const D3D12_RESOURCE_STATES Before,
						   const D3D12_RESOURCE_STATES After)
{
	D3D12_RESOURCE_BARRIER Barrier = {
	  .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
	  .Transition =
		  {
			.pResource = Resource,
			.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
			.StateBefore = Before,
			.StateAfter = After,
		  },
	};
	ID3D12GraphicsCommandList_ResourceBarrier(CommandList, 1, &Barrier);
}