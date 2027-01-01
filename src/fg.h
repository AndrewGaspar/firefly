#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>

// Firefly only. Call tag for valid depth (0) and motion (1) resources.
namespace fg {
using Present = HRESULT (STDMETHODCALLTYPE *)(IDXGISwapChain*, UINT, UINT);
void initialize(ID3D12CommandQueue* queue);
void tag(UINT type, ID3D12Resource* resource, UINT state, UINT width, UINT height, UINT viewport);
void camera(const void* legacyConstants, UINT viewport);
void capture(ID3D12GraphicsCommandList* list, UINT viewport);
void submitted(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists);
void present(IDXGISwapChain* chain, ID3D12CommandQueue* queue, UINT interval,
             UINT flags, Present original, bool gameQueriesIndex);
void resize();
}
