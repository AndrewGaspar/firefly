#include "stereo.h"
#include "gpu_timer.h"

#include "log.h"
#include "settings.h"
#include "stereo_ps.h"
#include "stereo_vs.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <wrl/client.h>
#include "hud.h"
#ifdef QUIVER_NATIVE_DEPTH
#include "../research/depth/native.h"
#endif
#ifdef FIREFLY_UI_PROBE
#include "../research/ui/probe.h"
#endif
#ifdef QUIVER_DEPTH_PROBE
#include "../research/depth/probe.h"
#endif

namespace stereo {
namespace {
using Microsoft::WRL::ComPtr;
using Texture = ComPtr<ID3D12Resource>;
constexpr auto read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr auto source = D3D12_RESOURCE_STATE_COPY_SOURCE;
constexpr auto dest = D3D12_RESOURCE_STATE_COPY_DEST;
constexpr auto display = D3D12_RESOURCE_STATE_PRESENT;
constexpr auto target = D3D12_RESOURCE_STATE_RENDER_TARGET;

std::atomic_bool latestDepth{false}, sdr{true};
SRWLOCK lock = SRWLOCK_INIT;
struct Guard {
    Guard() { AcquireSRWLockExclusive(&lock); }
    ~Guard() { ReleaseSRWLockExclusive(&lock); }
};

bool ok(HRESULT hr, const char* what) {
    if (SUCCEEDED(hr)) return true;
    static unsigned errors = 0;
    if (errors++ < 10) modLog("stereo: %s failed (0x%08lx)", what, hr);
    return false;
}

struct DepthFormat {
    DXGI_FORMAT copy, srv;
};
DepthFormat formats(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_R32_FLOAT:
        return {DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT};
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_R16_UNORM:
        return {DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_R16_UNORM};
    case DXGI_FORMAT_R16_FLOAT:
        return {DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_R16_FLOAT};
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R24G8_TYPELESS:
        return {DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_R24_UNORM_X8_TYPELESS};
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_R32G8X24_TYPELESS:
        return {DXGI_FORMAT_R32G8X24_TYPELESS, DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS};
    default:
        return {};
    }
}

void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* texture,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    if (before == after) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    // Only mip zero of plane zero is used, even on a depth-stencil resource.
    b.Transition = {texture, 0, before, after};
    list->ResourceBarrier(1, &b);
}

void copy(ID3D12GraphicsCommandList* list, ID3D12Resource* dst, ID3D12Resource* src) {
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = src;
    to.pResource = dst;
    from.Type = to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
}

bool texture(ID3D12Device* device, Texture& out, UINT width, UINT height, DXGI_FORMAT format) {
    if (out) {
        auto old = out->GetDesc();
        if (old.Width == width && old.Height == height && old.Format == format) return true;
    }
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = width;
    d.Height = height;
    d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Format = format;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    Texture replacement;
    if (!ok(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, dest, nullptr,
            IID_PPV_ARGS(&replacement)), "create scratch texture")) return false;
    out.Swap(replacement);
    return true;
}

void view(ID3D12Device* device, ID3D12Resource* tex, DXGI_FORMAT format,
          D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = format;
    desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    desc.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(tex, &desc, handle);
}

struct Projection {
    float invWidth, invHeight;
    UINT width, height;
    float scale, bias, convergence, halfSeparation, halfCrossed;
    UINT useScene;
};
static_assert(sizeof(Projection) == 10 * sizeof(UINT));

// The engine can record the next DLSS evaluation before the previous
// Present. A CPU "captured" flag then skips a copy or consumes it too early.
// A one-word marker travels on the queue with the depth copy. The shader
// consumes it and Present clears it, even when several lists are in flight.
bool buffer(ID3D12Device* device, Texture& resource, D3D12_HEAP_TYPE type,
            D3D12_RESOURCE_STATES initial) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = 8;
    d.Height = d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    return ok(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, initial, nullptr,
              IID_PPV_ARGS(&resource)), "depth marker buffer");
}

struct Marker {
    Texture words, flag;

    bool init(ID3D12Device* device) {
        if (flag) return true;
        if (!buffer(device, words, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ))
            return false;
        D3D12_RANGE none{};
        void* data = nullptr;
        if (!ok(words->Map(0, &none, &data), "map marker words")) return false;
        static_cast<UINT*>(data)[0] = 0;
        static_cast<UINT*>(data)[1] = 1;
        words->Unmap(0, nullptr);
        return buffer(device, flag, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
    }

    void write(ID3D12GraphicsCommandList* list, bool valid, UINT64 offset = 0) {
        // The buffer promotes to COPY_DEST on the evaluation list. All
        // buffers decay to COMMON at the end of each ExecuteCommandLists.
        list->CopyBufferRegion(flag.Get(), offset, words.Get(), valid ? 4 : 0, 4);
    }
};

struct Frame {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12DescriptorHeap> views, rtv;
    ComPtr<ID3D12PipelineState> pipeline;
    Texture colour, depth, scene, readback;
    UINT64 submitted{};
    bool sampled = false;
    GpuTimer timer;

    // Diagnostics only. Recycle after the slot fence, never stall for a read.
    bool hadDepth(unsigned& hudFrames) {
        if (!sampled) return false;
        sampled = false;
        D3D12_RANGE bytes{0, sizeof(UINT) * 2}, none{};
        void* data = nullptr;
        if (!ok(readback->Map(0, &bytes, &data), "read depth flag")) return false;
        bool valid = *static_cast<UINT*>(data) == 1;
        hudFrames += unsigned(static_cast<UINT*>(data)[1] == 1);
        readback->Unmap(0, &none);
        return valid;
    }

    bool prepare(ID3D12Device* device, ID3D12PipelineState* pso) {
        if (!allocator && !ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&allocator)), "create allocator")) return false;
        D3D12_DESCRIPTOR_HEAP_DESC h{};
        h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        h.NumDescriptors = 1;
        if (!rtv && !ok(device->CreateDescriptorHeap(&h, IID_PPV_ARGS(&rtv)), "RTV heap")) return false;
        h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        h.NumDescriptors = 3;
        h.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (!views && !ok(device->CreateDescriptorHeap(&h, IID_PPV_ARGS(&views)), "SRV heap")) return false;
        if (!readback && !buffer(device, readback, D3D12_HEAP_TYPE_READBACK, dest)) return false;
        pipeline = pso;
        if (!list) return ok(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
            allocator.Get(), pso, IID_PPV_ARGS(&list)), "create command list");
        return ok(allocator->Reset(), "reset allocator") &&
               ok(list->Reset(allocator.Get(), pso), "reset command list");
    }
};

void captureScene(hud::List*, ID3D12Resource*, hud::Barriers, D3D12_RESOURCE_STATES);

struct Renderer {
    static constexpr unsigned count = 4;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pso;
    DXGI_FORMAT format{};
    UINT64 serial{};
    Frame frames[count];
    bool failed = false;
    unsigned depthFrames = 0, recordings = 0, overlaps = 0;
    unsigned timedFrames = 0;
    double timeMs = 0, peakMs = 0;
    bool timing = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) &&
               GetEnvironmentVariableW(L"QUIVER_STEREO_TIMING", value, 2) == 1 && value[0] == L'1';
    }();

    Marker marker;
    Texture depth, scene;
    unsigned hudFrames = 0;
    DXGI_FORMAT srv{};
    Projection projection{};
    bool recorded = false, active = false, sceneBound = false;

    Frame& frame() { return frames[serial % count]; }

    // Never reset an allocator or rewrite shader-visible descriptors still
    // in flight. Bound the wait even if the device has stopped responding.
    bool complete(UINT64 value) {
        if (!value) return true;
        for (int i = 0; i < 100; ++i) {
            UINT64 done = fence->GetCompletedValue();
            if (done == UINT64_MAX) return false;
            if (done >= value) return true;
            Sleep(1);
        }
        return false;
    }

    bool ready(ID3D12DeviceChild* child) {
        if (failed) return false;
        if (!device && !ok(child->GetDevice(IID_PPV_ARGS(&device)), "get device")) return false;
        if (!fence && !ok(device->CreateFence(0, D3D12_FENCE_FLAG_NONE,
            IID_PPV_ARGS(&fence)), "create fence")) return false;
        return marker.init(device.Get());
    }

    bool signature() {
        D3D12_DESCRIPTOR_RANGE range{};
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = 3;
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable = {1, &range};
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants = {0, 0, 10};
        params[0].ShaderVisibility = params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[2].Descriptor = {3, 0};
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.MaxAnisotropy = 1;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rs{3, params, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob;
        // A DXGI proxy can load before the game's D3D12 runtime does.
        // Resolve lazily to avoid forcing a loader dependency in that order.
        auto serialize = std::bit_cast<decltype(&D3D12SerializeRootSignature)>(
            GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12SerializeRootSignature"));
        return serialize &&
               ok(serialize(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr),
                  "serialize root signature") &&
               ok(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                  IID_PPV_ARGS(&root)), "root signature");
    }

    bool pipeline(DXGI_FORMAT f) {
        if (pso && format == f) return true;
        if (!root && !signature()) return false;
        modLog("stereo: creating pipeline for format %u", unsigned(f));
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
        d.pRootSignature = root.Get();
        d.VS = {stereo_vs, sizeof(stereo_vs)};
        d.PS = {stereo_ps, sizeof(stereo_ps)};
        auto& blend = d.BlendState.RenderTarget[0];
        blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ZERO;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        d.SampleMask = UINT_MAX;
        d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        d.RasterizerState.DepthClipEnable = TRUE;
        d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        d.NumRenderTargets = d.SampleDesc.Count = 1;
        d.RTVFormats[0] = format = f;
        return ok(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso)), "graphics pipeline");
    }

    bool render(IDXGISwapChain* chain, ID3D12CommandQueue* queue,
                float separation, float convergence, bool swapEyes) {
        if (serial == 0) modLog("stereo: acquire first buffer");
        ComPtr<IDXGISwapChain3> sc;
        Texture back;
        if (!ok(chain->QueryInterface(IID_PPV_ARGS(&sc)), "get IDXGISwapChain3") ||
            !ok(sc->GetBuffer(sc->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back)), "get buffer"))
            return false;

        auto d = back->GetDesc();
        if (serial == 0) modLog("stereo: buffer=%p format=%u flags=%#x samples=%u, preparing pipeline",
                                back.Get(), unsigned(d.Format), unsigned(d.Flags), d.SampleDesc.Count);
        if (d.SampleDesc.Count != 1 || !(d.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
            return false;
        UINT w = UINT(d.Width), h = d.Height;
        Frame& f = frame();
        if (!pipeline(d.Format) || !texture(device.Get(), f.colour, w, h, d.Format) ||
            !f.prepare(device.Get(), pso.Get())) return false;

        if (serial == 0) modLog("stereo: prepared, creating views");
        bool hadDepth = f.hadDepth(hudFrames);
        auto cpu = f.views->GetCPUDescriptorHandleForHeapStart();
        view(device.Get(), f.colour.Get(), d.Format, cpu);
        cpu.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        view(device.Get(), active ? depth.Get() : nullptr,
             active ? srv : DXGI_FORMAT_R32_FLOAT, cpu);
        const auto options = settings::get();
        bool useScene = active && options.protectHud && sdr.load(std::memory_order_relaxed) &&
                        d.Format == hud::format &&
                        hud::enable(f.list.Get(), w, h, captureScene) &&
                        texture(device.Get(), scene, w, h, d.Format);
        if (!useScene) hud::disable();
        f.scene = scene;
        cpu.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        view(device.Get(), useScene ? f.scene.Get() : nullptr, d.Format, cpu);
        auto rtv = f.rtv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(back.Get(), nullptr, rtv);

        Projection constants = projection;
        constants.invWidth = 1.f / w;
        constants.invHeight = 1.f / h;
        constants.convergence = convergence;
        constants.halfSeparation = active ? (swapEyes ? -0.5f : 0.5f) * separation : 0.f;
        constants.halfCrossed = 0.5f * options.maxCrossed;
        // The first frame after enabling or resizing only arms capture.
        // Ignore any marker left by a previously recorded game list.
        constants.useScene = UINT(useScene && sceneBound);
        sceneBound = false;
        auto list = f.list.Get();
#ifdef QUIVER_NATIVE_DEPTH
        native_depth::arm(list, w, h, options, sdr.load(std::memory_order_relaxed));
#endif
        if (timing) {
            if (!f.timer.init(device.Get(), queue)) {
                modLog("stereo: GPU timestamps unavailable");
                timing = false;
            } else {
                const double ms = f.timer.milliseconds();
                if (ms >= 0) {
                    ++timedFrames;
                    timeMs += ms;
                    peakMs = std::max(peakMs, ms);
                }
                f.timer.start(list);
            }
        }
#ifdef FIREFLY_UI_PROBE
        if (active) ui_probe::arm(list, w, h, back.Get());
#endif
#ifdef QUIVER_DEPTH_PROBE
        depth_probe::arm(list);
#endif
        transition(list, back.Get(), display, source);
        copy(list, f.colour.Get(), back.Get());
        transition(list, back.Get(), source, target);
        transition(list, f.colour.Get(), dest, read);
        if (active) transition(list, depth.Get(), dest, read);
        if (useScene) transition(list, f.scene.Get(), dest, read);
        auto markerRead = read | source;
        transition(list, marker.flag.Get(), D3D12_RESOURCE_STATE_COMMON, markerRead);

        D3D12_VIEWPORT viewport{0, 0, float(w), float(h), 0, 1};
        D3D12_RECT rect{0, 0, LONG(w), LONG(h)};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &rect);
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->SetGraphicsRootSignature(root.Get());
        ID3D12DescriptorHeap* heaps[]{f.views.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootDescriptorTable(0, f.views->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRoot32BitConstants(1, 10, &constants, 0);
        list->SetGraphicsRootShaderResourceView(2, marker.flag->GetGPUVirtualAddress());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3, 1, 0, 0);

        list->CopyBufferRegion(f.readback.Get(), 0, marker.flag.Get(), 0, 8);
        transition(list, marker.flag.Get(), markerRead, dest);
        marker.write(list, false);
        marker.write(list, false, 4);
        if (active) transition(list, depth.Get(), read, dest);
        if (useScene) transition(list, f.scene.Get(), read, dest);
        transition(list, f.colour.Get(), read, dest);
        transition(list, back.Get(), target, display);
        if (timing) f.timer.stop(list);
        if (serial == 0) modLog("stereo: closing and submitting command list");
        if (!ok(list->Close(), "close command list")) return false;
        ID3D12CommandList* lists[]{list};
        queue->ExecuteCommandLists(1, lists);
        f.sampled = true;
        sceneBound = useScene;
        latestDepth.store(hadDepth, std::memory_order_relaxed);
        depthFrames += unsigned(hadDepth);
        if (serial == 0 || (serial + 1) % 600 == 0) {
            modLog("stereo: HSBS %ux%u format=%u frame=%llu depth=%u depthFrames=%u recordings=%u overlaps=%u sep=%.4f convergence=%.3f swap=%u",
                   w, h, unsigned(d.Format), serial, unsigned(hadDepth), depthFrames,
                   recordings, overlaps, separation,
                   convergence, unsigned(swapEyes));
            if (timedFrames) {
                modLog("stereo: GPU composite frames=%u meanMs=%.3f peakMs=%.3f",
                       timedFrames, timeMs / timedFrames, peakMs);
                timedFrames = 0;
                timeMs = peakMs = 0;
            }
            if (useScene) modLog("stereo: HUD frames=%u", hudFrames);
            if (serial) depthFrames = recordings = overlaps = hudFrames = 0;
        }
        return true;
    }
};

// Lifetime follows the process. Avoid calling COM from static destructors
// during Wine teardown. No swapchain or buffer reference survives Present.
Renderer& renderer() {
    static auto* r = new Renderer;
    return *r;
}

void captureScene(hud::List* list, ID3D12Resource* scene, hud::Barriers original,
                  D3D12_RESOURCE_STATES before) {
    Guard guard;
    auto& r = renderer();
    if (!r.active || !r.scene || r.failed) return;
    auto d = scene->GetDesc();
    auto s = r.scene->GetDesc();
    if (d.Width != s.Width || d.Height != s.Height || d.Format != s.Format) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {scene, 0, before, source};
    original(list, 1, &b);
    copy(list, r.scene.Get(), scene);
    r.marker.write(list, true, 4);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    original(list, 1, &b);
}
}

void initialize(ID3D12CommandQueue* queue) {
    if (!queue || queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    ComPtr<ID3D12Device> device;
    if (!ok(queue->GetDevice(IID_PPV_ARGS(&device)), "get presentation device")) return;
    Guard guard;
    auto& r = renderer();
    if (!r.device) {
        r.device = device;
        modLog("stereo: presentation device %p from queue %p", device.Get(), queue);
    }
}

void colorSpace(DXGI_COLOR_SPACE_TYPE value) {
    sdr.store(value == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, std::memory_order_relaxed);
}

void capture(ID3D12GraphicsCommandList* list, ID3D12Resource* depth,
             D3D12_RESOURCE_STATES state, UINT width, UINT height,
             bool inverted, float nearZ, float farZ) {
    if (!list || !depth || list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    Guard guard;
    auto& r = renderer();
    if (!r.ready(list)) return;

    auto d = depth->GetDesc();
    auto fmt = formats(d.Format);
    if (!fmt.srv || d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        d.SampleDesc.Count != 1 || d.DepthOrArraySize != 1) {
        static bool warned = false;
        if (!warned) modLog("stereo: unsupported depth texture format %u", unsigned(d.Format));
        warned = true;
        return;
    }
    // If the texture layout changes between two recordings in the same CPU
    // interval, retain the old resource until its submission is fenced.
    if (r.recorded) {
        auto old = r.depth->GetDesc();
        if (old.Width != d.Width || old.Height != d.Height || old.Format != fmt.copy) return;
    }
    if (!texture(r.device.Get(), r.depth, UINT(d.Width), d.Height, fmt.copy)) return;
    if (!width || width > d.Width) width = UINT(d.Width);
    if (!height || height > d.Height) height = d.Height;
    if (nearZ > farZ && farZ > 0) std::swap(nearZ, farZ);
    float nearInv = nearZ > 0 && std::isfinite(nearZ) ? 1.f / nearZ : 10.f;
    float farInv = farZ > nearZ ? 1.f / farZ : 0;
    r.projection = {0, 0, width, height, inverted ? nearInv - farInv : farInv - nearInv,
                    inverted ? farInv : nearInv, 0, 0, 0};
    r.srv = fmt.srv;
#ifdef QUIVER_DEPTH_PROBE
    if (depth_probe::armed.load()) depth_probe::event("dlss", list, depth);
#endif
    if ((state & source) == 0) transition(list, depth, state, source);
    copy(list, r.depth.Get(), depth);
    r.marker.write(list, true);
    if ((state & source) == 0) transition(list, depth, source, state);
    ++r.recordings;
    if (r.recorded) ++r.overlaps;
    r.active = r.recorded = true;
    static bool first = true;
    if (first) modLog("stereo: captured depth %ux%u (%llux%u) format=%u state=0x%x near=%g far=%g inverted=%u",
                      width, height, d.Width, d.Height, unsigned(d.Format), unsigned(state),
                      nearZ, farZ, unsigned(inverted));
    first = false;
}

bool present(IDXGISwapChain* chain, ID3D12CommandQueue* queue, float separation,
             float convergence, bool swapEyes) {
    if (!chain || !queue || queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
    Guard guard;
    auto& r = renderer();
    Frame& f = r.frame();
    if (!(separation > 0)) {
        hud::disable();
#ifdef QUIVER_NATIVE_DEPTH
        native_depth::disable();
#endif
        latestDepth.store(false, std::memory_order_relaxed);
        r.active = r.sceneBound = false;
        if (!r.recorded) return false;
    }
    if (r.serial == 0) modLog("stereo: first Present chain=%p queue=%p", chain, queue);
    if (!r.ready(queue) || !r.complete(f.submitted)) return false;
    f.depth = r.depth; // Keep the shared surface alive through its last use.
    bool packed = separation > 0 && r.render(chain, queue, std::min(0.1f, separation),
                                               convergence, swapEyes);
    // Even a toggle to mono can leave a depth copy outstanding on the game
    // list. Retire it with the same fence as a successful composition.
    if (packed || r.recorded) {
        r.recorded = false;
        f.submitted = ++r.serial;
        r.failed = !ok(queue->Signal(r.fence.Get(), f.submitted), "signal fence");
    }
    return packed;
}

bool hasDepth() {
    return latestDepth.load(std::memory_order_relaxed);
}

void resize() {
    Guard guard;
#ifdef QUIVER_NATIVE_DEPTH
    native_depth::disable();
#endif
    hud::disable();
    latestDepth.store(false, std::memory_order_relaxed);
    auto& r = renderer();
    r.active = r.sceneBound = false;
    if (!r.complete(r.serial)) modLog("stereo: resize fence timed out");
}
}
