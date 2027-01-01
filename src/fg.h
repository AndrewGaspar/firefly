#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>
#include "eyes.h"

// Shared guide collection for optional NGX paths. Depth is 0 and motion is 1.
namespace fg {
using Present = HRESULT (STDMETHODCALLTYPE *)(IDXGISwapChain*, UINT, UINT);
// Direct DLSS-G startup choice and readouts from its first successful proxy blit.
bool requested();
bool prepared();
const char* presentationIssue(); // null if no known incompatibility
unsigned maxMultiplier();
float presentationRatio();
bool tracking(); // install command queue markers for either optional path
void colorSpace(DXGI_COLOR_SPACE_TYPE value);
bool neuralAllowed(); // build eligibility before startup options are loaded
bool neuralRequested(); // keep the same compositor inputs for original/processed comparisons
bool sdrOutput();
bool neuralAvailable();
bool neuralActive();
void initialize(ID3D12CommandQueue* queue);
void tag(UINT type, ID3D12Resource* resource, UINT state, UINT width, UINT height, UINT viewport,
         const eyes::Frame& frame = {});
void camera(const void* constants, UINT viewport, bool modern = false, const eyes::Frame& frame = {});
void capture(ID3D12GraphicsCommandList* list, UINT viewport, const eyes::Frame& frame = {});
void submitted(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists);
// Number of additional physical flips that actually returned S_OK.
unsigned present(IDXGISwapChain* chain, ID3D12CommandQueue* queue, UINT interval,
                 UINT flags, Present original, bool virtualBuffers, const eyes::Frame& frame = {}, bool completed = false);
void resize();
}
