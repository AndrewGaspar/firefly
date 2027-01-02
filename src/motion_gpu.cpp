#include "motion_gpu.h"
#include "motion_repair.h"
#include "motion_pose.h"
#include "motion_cs.h"
#include "log.h"

namespace motion {
namespace {
constexpr UINT words = 48;
struct Constants {
    fg::RepairConstants current;
    float previous[4], precise[16];
};
static_assert(sizeof(Constants) == words * sizeof(UINT));
static_assert(offsetof(fg::RepairConstants, previousConvergence) == 96);
static_assert(offsetof(Constants, previous) == 112 && offsetof(Constants, precise) == 128);
constexpr auto read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr auto rg = DXGI_FORMAT_R16G16_FLOAT;

DXGI_FORMAT format(ID3D12Resource* resource, UINT width, UINT height) {
    if (!resource) return DXGI_FORMAT_UNKNOWN;
    const auto d = resource->GetDesc();
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.Width != width || d.Height != height ||
        d.SampleDesc.Count != 1 || d.DepthOrArraySize != 1 || d.MipLevels != 1 ||
        (d.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))
        return DXGI_FORMAT_UNKNOWN;
    return d.Format;
}

DXGI_FORMAT depthView(DXGI_FORMAT type) {
    if (type == DXGI_FORMAT_R32G8X24_TYPELESS) return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    if (type == DXGI_FORMAT_R32_TYPELESS || type == DXGI_FORMAT_R32_FLOAT) return DXGI_FORMAT_R32_FLOAT;
    return DXGI_FORMAT_UNKNOWN;
}

bool allocate(ID3D12Device* device, Slot& slot, UINT width, UINT height) {
    if (!slot.heap) {
        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.NumDescriptors = 7;
        heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&slot.heap)))) return false;
    }
    if (format(slot.output.Get(), width, height) == rg) return true;
    D3D12_RESOURCE_DESC texture{};
    texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture.Width = width;
    texture.Height = height;
    texture.Format = rg;
    texture.DepthOrArraySize = texture.MipLevels = texture.SampleDesc.Count = 1;
    texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    slot.output.Reset();
    return SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
        &texture, read, nullptr, IID_PPV_ARGS(&slot.output)));
}
} // namespace

bool enabled() {
    static const bool active = [] {
        char mode[2]{};
        const bool bypass = GetEnvironmentVariableA("QUIVER_MOTION_REPAIR", mode, sizeof(mode)) == 1 &&
                            mode[0] == '0';
        if (bypass) modLog("Motion repair disabled by QUIVER_MOTION_REPAIR=0");
        return !bypass;
    }();
    return active;
}

bool Recorder::initialize(ID3D12Device* device) {
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support{rg, {}, {}};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
        !(support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE)) return false;

    D3D12_DESCRIPTOR_RANGE ranges[] = {
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 6, 0, 0, 0},
        {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 6}
    };
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable = {2, ranges};
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants = {0, 0, words};
    D3D12_ROOT_SIGNATURE_DESC signature{2, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    if (FAILED(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr)) ||
        FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                           IID_PPV_ARGS(&root)))) return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = root.Get();
    desc.CS = {g_motionCS, sizeof(g_motionCS)};
    return SUCCEEDED(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipeline)));
}

ID3D12Resource* Recorder::record(ID3D12Device* device, ID3D12GraphicsCommandList* list, Slot& slot,
                                 const View& left, const View& right, UINT width, UINT height,
                                 const History* previous) {
    slot.precise = false;
    if (!enabled() || unavailable || !device || !list || left.vectors == right.vectors ||
        left.depth == right.depth || !width || !height) return nullptr;
    Constants constants{};
    if (!fg::repairConstants(constants.current, left.eye, right.eye, left.camera, right.camera, width, height)) {
        wchar_t trace[2]{};
        if (!cameraRejected && GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) &&
            GetEnvironmentVariableW(L"QUIVER_PAIR_TRACE", trace, 2) == 1 && trace[0] == L'1') {
            cameraRejected = true;
            for (const View* view : {&left, &right}) {
                const auto& c = view->camera;
                const auto& f = view->eye;
                const auto& p = c.matrices[0];
                const auto& prev = c.matrices[3];
                modLog("Motion repair camera rejected frame=%llu pair=%llu eye=%u size=%ux%u "
                       "reset=%d,%u paused=%u ortho=%u 3D=%u motion=%u dilated=%u jittered=%u "
                       "scale=%g,%g jitter=%g,%g stereo=%g,%g projection=%g,%g,%g,%g,%g prev=%g,%g,%g,%g "
                       "p21=%g head=%g,%g,%g previousHeadScale=%g",
                       f.number, f.pair, f.eye, width, height, int(f.reset), c.reset, c.paused,
                       c.ortho, c.is3D, c.motion, c.dilated, c.jittered, c.scale[0], c.scale[1],
                       c.jitter[0], c.jitter[1], f.separation, f.convergence, p[8], p[10], p[11],
                       p[14], p[15], prev[12], prev[13], prev[14], prev[15], p[9],
                       f.headX, f.headY, f.headScale, f.previousHeadScale);
            }
        }
        return nullptr;
    }
    const auto depth = depthView(format(left.depth, width, height));
    if (depth == DXGI_FORMAT_UNKNOWN || depthView(format(right.depth, width, height)) != depth ||
        format(left.vectors, width, height) != rg || format(right.vectors, width, height) != rg) {
        if (!resourceRejected) {
            resourceRejected = true;
            modLog("Motion repair unsupported inputs size=%ux%u depth=%u,%u motion=%u,%u", width, height,
                   format(left.depth, width, height), format(right.depth, width, height),
                   format(left.vectors, width, height), format(right.vectors, width, height));
        }
        return nullptr;
    }
    if (!pipeline && !initialize(device)) {
        unavailable = true;
        modLog("Motion repair unavailable on this device, using native vectors");
        return nullptr;
    }
    if (!allocate(device, slot, width, height)) {
        unavailable = true;
        modLog("Motion repair allocation failed, using native vectors until resize");
        return nullptr;
    }

    ID3D12Resource* inputs[] = {left.depth, right.depth, left.vectors, right.vectors, left.depth, right.depth};
    // All descriptors must be valid, even when the shader sees previous.w=0.
    if (previous && depthView(format(previous->depth[0], width, height)) == depth &&
        depthView(format(previous->depth[1], width, height)) == depth) {
        inputs[4] = previous->depth[0];
        inputs[5] = previous->depth[1];
        constants.previous[0] = previous->jitterX;
        constants.previous[1] = previous->jitterY;
        constants.previous[2] = previous->depthA;
        constants.previous[3] = previous->depthB;
        if (previous->oldLeft && previous->oldRight)
            slot.precise = fg::pose::stable(constants.precise, left.camera, right.camera,
                                            *previous->oldLeft, *previous->oldRight, width, height);
    }
    auto handle = slot.heap->GetCPUDescriptorHandleForHeapStart();
    const auto stride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    for (unsigned i = 0; i < 6; ++i) {
        srv.Format = i == 2 || i == 3 ? rg : depth;
        device->CreateShaderResourceView(inputs[i], &srv, handle);
        handle.ptr += stride;
    }
    auto* output = slot.output.Get();
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    uav.Format = rg;
    device->CreateUnorderedAccessView(output, nullptr, &uav, handle);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {output, 0, read, write};
    list->ResourceBarrier(1, &barrier);
    ID3D12DescriptorHeap* heaps[] = {slot.heap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetPipelineState(pipeline.Get());
    list->SetComputeRootSignature(root.Get());
    list->SetComputeRootDescriptorTable(0, slot.heap->GetGPUDescriptorHandleForHeapStart());
    list->SetComputeRoot32BitConstants(1, words, &constants, 0);
    list->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
    barrier.Transition = {output, 0, write, read};
    list->ResourceBarrier(1, &barrier);
    return output;
}
} // namespace motion
