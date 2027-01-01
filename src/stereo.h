#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>
#include "eyes.h"

namespace stereo {
// Prefer the native presentation queue's device to an evaluation proxy.
void initialize(ID3D12CommandQueue* queue);

// Successful SetColorSpace1 on the game's presentation chain.
void colorSpace(DXGI_COLOR_SPACE_TYPE value);

// Optional lab proof that a game evaluation actually reached the GPU
// before a particular back buffer. The sign is from SL's clip-X shift.
void tag(ID3D12GraphicsCommandList* list, const eyes::Frame& frame, int sign);

// Call on the evaluation list before evaluation, while depth is valid. Width
// and height are the active top-left render extent (0 uses the full resource).
void capture(ID3D12GraphicsCommandList* list, ID3D12Resource* depth,
             D3D12_RESOURCE_STATES state, UINT width, UINT height,
             bool inverted, float nearZ, float farZ);

// Call before Present on its direct queue. Separation is the full far-plane
// disparity as a fraction of eye width, convergence a distance in game units.
// Returns true if packed half-SBS was submitted, including flat frames when
// there's no depth this frame. Zero separation switches back to mono.
struct Presentation {
    bool packed{};
    bool paired{}; // includes a repeated complete pair
    bool held{};   // caller must advance the virtual ring without a DXGI flip
};
Presentation present(IDXGISwapChain* chain, ID3D12CommandQueue* queue,
                     float separation, float convergence, bool swapEyes,
                     const eyes::Frame* camera, bool mayHold);

// Call after present() and before the next render or resize on the same
// direct queue. Both returned textures are AddRef'd in COPY_DEST state,
// in camera order regardless of the display swap. Restore after use.
bool pairColors(const eyes::Frame& right, ID3D12Resource** left, ID3D12Resource** rightColor);
// Inputs in NON_PIXEL_SHADER_RESOURCE, target in PRESENT, all restored
// before returning. Caller fences slot [0,17] before reusing it.
bool packGenerated(ID3D12GraphicsCommandList* list, ID3D12Resource* left,
                   ID3D12Resource* right, ID3D12Resource* physical, bool swap, unsigned slot,
                   unsigned interpolation);

// If available, the caller keeps this AddRef'd model input through its
// queue fence. It is already in NON_PIXEL_SHADER_RESOURCE.
bool neuralScene(const eyes::Frame& frame, ID3D12Resource** scene);
// Full native and neural inputs in NON_PIXEL_SHADER_RESOURCE, a distinct
// output in UNORDERED_ACCESS. All states restored, slot [0,5] caller-fenced.
bool blendNeural(ID3D12GraphicsCommandList* list, ID3D12Resource* native,
                 ID3D12Resource* enhanced, ID3D12Resource* target, unsigned slot,
                 float amount, int look, const eyes::Frame& frame);

// Most recently retired GPU frame, about four frames behind the display.
bool hasDepth();

// Call before resizing the swapchain, never under loader lock.
void resize();
}
