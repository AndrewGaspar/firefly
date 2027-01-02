#pragma once
#include "fg_camera.h"
#include <d3d12.h>
#include <wrl/client.h>

// The two consumers run at different points in the frame. Each owns
// its own Recorder on a single device and fences its own Slot ring.
namespace motion {
struct View {
    const eyes::Frame& eye;
    const fg::Camera& camera;
    ID3D12Resource* depth;
    ID3D12Resource* vectors;
};

struct History {
    ID3D12Resource* depth[2]{};
    float jitterX{}, jitterY{}, depthA{}, depthB{};
    const fg::Camera *oldLeft{}, *oldRight{};
};

struct Slot {
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
    Microsoft::WRL::ComPtr<ID3D12Resource> output;
    bool precise{};
};

bool enabled();

class Recorder {
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline;
    bool unavailable{}, cameraRejected{}, resourceRejected{};

    bool initialize(ID3D12Device* device);

public:
    // A valid pipeline distinguishes a transient slot allocation failure
    // from unsupported hardware. Keep the pipeline alive for pending lists.
    void retryAllocation() { if (pipeline) unavailable = false; }

    // All inputs and the returned texture are NON_PIXEL_SHADER_RESOURCE.
    // Call on a list where the compute state and descriptor heaps can be
    // rebound. Keep both inputs, the recorder and slot alive until retirement.
    // A nullptr means the original right vectors must be used unchanged.
    ID3D12Resource* record(ID3D12Device*, ID3D12GraphicsCommandList*, Slot&,
                           const View& left, const View& right, UINT width, UINT height,
                           const History* previous = nullptr);
};
} // namespace motion
