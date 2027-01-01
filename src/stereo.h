#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>

namespace stereo {
// Prefer the native presentation queue's device to an evaluation proxy.
void initialize(ID3D12CommandQueue* queue);

// Successful SetColorSpace1 on the game's presentation chain.
void colorSpace(DXGI_COLOR_SPACE_TYPE value);

// Call on the evaluation list before evaluation, while depth is valid. Width
// and height are the active top-left render extent (0 uses the full resource).
void capture(ID3D12GraphicsCommandList* list, ID3D12Resource* depth,
             D3D12_RESOURCE_STATES state, UINT width, UINT height,
             bool inverted, float nearZ, float farZ);

// Call before Present on its direct queue. Separation is the full far-plane
// disparity as a fraction of eye width, convergence a distance in game units.
// Returns true if packed half-SBS was submitted, including flat frames when
// there's no depth this frame. Zero separation switches back to mono.
bool present(IDXGISwapChain* chain, ID3D12CommandQueue* queue,
             float separation, float convergence, bool swapEyes);

// Most recently retired GPU frame, about four frames behind the display.
bool hasDepth();

// Call before resizing the swapchain, never under loader lock.
void resize();
}
