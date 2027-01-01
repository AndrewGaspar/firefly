#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>

// Part I laboratory experiment. The game indexes by frame number modulo
// three, while additional presentations advance the physical buffers.
namespace flip {
bool requested();
void track(IDXGISwapChain3* chain);
bool buffer(IDXGISwapChain* chain, UINT index, REFIID iid, void** out, HRESULT& hr);
UINT index(IDXGISwapChain3* chain, UINT physical);
bool blit(IDXGISwapChain* chain, ID3D12CommandQueue* queue);
void advance(IDXGISwapChain* chain, HRESULT hr);
void resize(IDXGISwapChain* chain);
}
