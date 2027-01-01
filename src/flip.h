#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>

// The game advances one logical buffer per rendered view. Generated
// presentations and held left views alter only the physical flip count.
namespace flip {
bool requested();
bool active(IDXGISwapChain* chain);
void track(IDXGISwapChain3* chain);
bool buffer(IDXGISwapChain* chain, UINT index, REFIID iid, void** out, HRESULT& hr);
UINT index(IDXGISwapChain3* chain, UINT physical);
bool blit(IDXGISwapChain* chain, ID3D12CommandQueue* queue);
void advance(IDXGISwapChain* chain, HRESULT hr);
void resize(IDXGISwapChain* chain);
}
