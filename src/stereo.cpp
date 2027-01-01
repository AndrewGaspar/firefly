#include "stereo.h"
#include "gpu_timer.h"
#include "pairing.h"

#include "log.h"
#include "settings.h"
#include "stereo_ps.h"
#include "stereo_vs.h"
#ifdef LOCAL_DLSSNR
#include "fg.h"
#include "neural_cs.h"
#endif
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <wrl/client.h>
#include "hud.h"
#include "game_buffer.h"
#include "flip.h"
#ifdef QUIVER_PAIR_BURST
#include "../research/pairs/burst.h"
#endif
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

bool texture(ID3D12Device* device, Texture& out, UINT width, UINT height, DXGI_FORMAT format,
             D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATES initial = dest) {
    if (out) {
        auto old = out->GetDesc();
        if (old.Width == width && old.Height == height && old.Format == format && old.Flags == flags) return true;
    }
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = width;
    d.Height = height;
    d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Format = format;
    d.Flags = flags;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    Texture replacement;
    if (!ok(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, initial, nullptr,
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
bool traceEnabled() {
    static const bool trace = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) &&
               GetEnvironmentVariableW(L"QUIVER_PAIR_TRACE", value, 2) == 1 && value[0] == L'1';
    }();
    return trace;
}

bool buffer(ID3D12Device* device, Texture& resource, D3D12_HEAP_TYPE type,
            D3D12_RESOURCE_STATES initial, UINT bytes = 32) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes;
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
        // A fixed table of 16-bit values lets a worker record two halves
        // of a frame number without writing to in-flight upload memory.
        // Both the live flags and this immutable SRV (used when packing
        // generated output) cover the shader's full 32-byte layout.
        const UINT count = traceEnabled() ? 65536 : 8;
        if (!buffer(device, words, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, count * 4))
            return false;
        D3D12_RANGE none{};
        void* data = nullptr;
        if (!ok(words->Map(0, &none, &data), "map marker words")) return false;
        for (UINT i = 0; i < count; ++i) static_cast<UINT*>(data)[i] = i;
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
    Texture colour, depth, scene, readback, firstEye, secondEye, delivered;
    Texture recordedScene, recordedFinal;
#ifdef LOCAL_DLSSNR
    Texture clean, cleanFlag;
    bool capturedClean{};
#endif
    UINT64 submitted{};
    bool sampled = false, newPair = false;
    UINT64 traceSerial{};
    UINT traceBuffer{};
    eyes::Frame expected{};
    GpuTimer timer;
#ifdef QUIVER_PAIR_BURST
    burst::Shot shot;
#endif

    // Diagnostics only. Recycle after the slot fence, never stall for a read.
    bool hadDepth(unsigned& hudFrames) {
        if (!sampled) return false;
        sampled = false;
        D3D12_RANGE bytes{0, sizeof(UINT) * 6}, none{};
        void* data = nullptr;
        if (!ok(readback->Map(0, &bytes, &data), "read depth flag")) return false;
        bool valid = *static_cast<UINT*>(data) == 1;
        hudFrames += unsigned(static_cast<UINT*>(data)[1] == 1);
        if (traceEnabled() && expected.stereo) {
            const auto* words = static_cast<UINT*>(data);
            const UINT number = words[2] | (words[3] << 16);
            const UINT eye = words[4] & 1;
            const int sign = int((words[4] >> 1) & 3) - 1;
            const bool seen = (words[4] & 8) != 0;
            modLog("GPU eye serial=%llu frame=%llu expected=%u seen=%u evaluated=%u eye=%u sign=%d matched=%u acquired=%u written=%d",
                   traceSerial, expected.number, expected.eye, unsigned(seen), number, eye,
                   seen ? sign : 0, unsigned(seen && number == UINT(expected.number) && expected.eye == eye),
                   traceBuffer, int(words[5]) - 1);
        }
        readback->Unmap(0, &none);
        return valid;
    }

    bool prepare(ID3D12Device* device, ID3D12PipelineState* pso) {
        if (!allocator && !ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&allocator)), "create allocator")) return false;
        D3D12_DESCRIPTOR_HEAP_DESC h{};
        h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        h.NumDescriptors = 3;
        if (!rtv && !ok(device->CreateDescriptorHeap(&h, IID_PPV_ARGS(&rtv)), "RTV heap")) return false;
        h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        h.NumDescriptors = 9;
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
void captureFinal(game_buffer::List*, ID3D12Resource*, UINT, game_buffer::Barriers);

struct Renderer {
    static constexpr unsigned count = 4;
    static constexpr unsigned generatedSlots = 18;
    ComPtr<ID3D12DescriptorHeap> generatedViews, generatedTargets;
    ComPtr<ID3D12PipelineState> generatedPipelines[generatedSlots];
    static_assert(count >= 3); // current render and both previous views
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> submissionQueue;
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
    Texture depth, scene, delivered;
    bool following{}, colourRecorded{};
    bool neural{};
    unsigned hudFrames = 0;
    DXGI_FORMAT srv{};
    Projection projection{};
    bool recorded = false, active = false, sceneBound = false;
    Pairing pairing;
    unsigned cameraFrames{}, pairs{}, repeats{}, flats{}, held{};
    bool trace = traceEnabled();

    void stopCapture() {
        pairing.clear();
        active = sceneBound = following = neural = false;
        hud::disable();
        game_buffer::enabled.store(false, std::memory_order_relaxed);
        latestDepth.store(false, std::memory_order_relaxed);
    }

    Frame& frame() { return frames[serial % count]; }
    Frame* lastPair() {
        if (!serial || failed) return nullptr;
        auto& f = frames[(serial - 1) % count];
        return f.sampled && f.newPair && f.traceSerial + 1 == serial && f.expected.stereo &&
               f.expected.eye == 1 && f.firstEye && f.secondEye ? &f : nullptr;
    }

    // Never reset an allocator or rewrite shader-visible descriptors still
    // in flight. Bound the wait even if the device has stopped responding.
    bool complete(UINT64 value) {
        if (!value) return true;
        for (int i = 0; i < 100; ++i) {
            UINT64 done = fence->GetCompletedValue();
            if (done == UINT64_MAX) {
                failed = true;
                stopCapture();
                return false;
            }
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

    bool bindQueue(ID3D12CommandQueue* queue) {
        if (submissionQueue.Get() == queue) return true;
        // A higher fence value on a second queue says nothing about the
        // first queue's work. Never cross-signal or reuse a recorded game
        // capture across this boundary.
        if (submissionQueue) {
            if (recorded || colourRecorded || !complete(serial)) return false;
            stopCapture();
        }
        submissionQueue = queue;
        return true;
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
                float separation, float convergence, bool swapEyes,
                const eyes::Frame* camera, bool mayHold, Presentation& result) {
        if (serial == 0) modLog("stereo: acquire first buffer");
        ComPtr<IDXGISwapChain3> sc;
        Texture back;
        if (!ok(chain->QueryInterface(IID_PPV_ARGS(&sc)), "get IDXGISwapChain3")) return false;
        const auto bufferIndex = sc->GetCurrentBackBufferIndex();
        if (!ok(sc->GetBuffer(bufferIndex, IID_PPV_ARGS(&back)), "get buffer"))
            return false;

        auto d = back->GetDesc();
        if (serial == 0) modLog("stereo: buffer=%p format=%u flags=%#x samples=%u, preparing pipeline",
                                back.Get(), unsigned(d.Format), unsigned(d.Flags), d.SampleDesc.Count);
        if (d.SampleDesc.Count != 1 || !(d.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
            return false;
        UINT w = UINT(d.Width), h = d.Height;
        Frame& f = frame();
        const auto& previous = frames[(serial + count - 1) % count];
        // Repeating through one suppressed right eye and the following
        // left can span all four slots. Preserve the old image while the
        // new left is recorded. The last display references retire it.
        if (camera && camera->eye == 0 && f.colour &&
            (f.colour == previous.firstEye || f.colour == previous.secondEye))
            f.colour.Reset();
        if (!pipeline(d.Format) || !texture(device.Get(), f.colour, w, h, d.Format,
                                            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            !f.prepare(device.Get(), pso.Get())) return false;

        if (serial == 0) modLog("stereo: prepared, creating views");
        bool hadDepth = f.hadDepth(hudFrames);
        Output output{};
        f.firstEye.Reset();
        f.secondEye.Reset();
        auto list = f.list.Get();
        const bool follow = (camera || neural) && !(d.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) &&
                            game_buffer::label(list, sc.Get(), back.Get(), captureFinal, flip::active(sc.Get())) &&
                            texture(device.Get(), delivered, w, h, d.Format);
        const bool consume = follow && following;
        game_buffer::enabled.store(follow, std::memory_order_relaxed);
        following = follow;
        f.delivered = delivered;
        if (!consume || !camera) pairing.clear();
        if (consume && camera) {
            output = pairing.next(*camera);
            if (output.action != Action::flat) {
                // A repeat references the last displayed pair in its
                // original display order, even across a suppressed frame.
                if (output.action == Action::repeat) {
                    f.firstEye = previous.firstEye;
                    f.secondEye = previous.secondEye;
                } else {
                    f.firstEye = previous.colour;
                    f.secondEye = f.colour;
                    if (output.swap) f.firstEye.Swap(f.secondEye);
                }
                auto compatible = [&](const Texture& eye) {
                    if (!eye) return false;
                    auto s = eye->GetDesc();
                    return s.Width == d.Width && s.Height == d.Height && s.Format == d.Format;
                };
                if (!compatible(f.firstEye) || !compatible(f.secondEye)) {
                    pairing.clear();
                    output = {};
                }
            }
        }
        const bool paired = output.action != Action::flat;
        const bool hold = mayHold && output.action == Action::repeat;
        auto cpu = f.views->GetCPUDescriptorHandleForHeapStart();
        view(device.Get(), paired ? f.firstEye.Get() : f.colour.Get(), d.Format, cpu);
        cpu.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        view(device.Get(), active ? depth.Get() : nullptr,
             active ? srv : DXGI_FORMAT_R32_FLOAT, cpu);
        const auto options = settings::get();
        bool useScene = ((active && options.protectHud) || neural) && sdr.load(std::memory_order_relaxed) &&
                        d.Format == hud::format &&
                        hud::enable(f.list.Get(), w, h, captureScene) &&
                        texture(device.Get(), scene, w, h, d.Format);
        if (!useScene) hud::disable();
        f.scene = scene;
        cpu.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        view(device.Get(), paired ? f.secondEye.Get() : useScene ? f.scene.Get() : nullptr, d.Format, cpu);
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
        constants.useScene = neural && !camera ? 4 : paired ? 2 : UINT(useScene && sceneBound);
#ifdef LOCAL_DLSSNR
        f.capturedClean = neural && useScene && sceneBound &&
            texture(device.Get(), f.clean, w, h, d.Format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) &&
            (f.cleanFlag || buffer(device.Get(), f.cleanFlag, D3D12_HEAP_TYPE_DEFAULT,
                                   D3D12_RESOURCE_STATE_COMMON));
#endif
        sceneBound = false;
#ifdef QUIVER_NATIVE_DEPTH
        if (camera) native_depth::disable();
        else native_depth::arm(list, w, h, options, sdr.load(std::memory_order_relaxed));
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
        D3D12_VIEWPORT viewport{0, 0, float(w), float(h), 0, 1};
        D3D12_RECT rect{0, 0, LONG(w), LONG(h)};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &rect);
        list->SetGraphicsRootSignature(root.Get());
        ID3D12DescriptorHeap* heaps[]{f.views.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootShaderResourceView(2, marker.flag->GetGPUVirtualAddress());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        auto markerRead = read | source;
        transition(list, marker.flag.Get(), D3D12_RESOURCE_STATE_COMMON, markerRead);
        if (consume) {
            // Vulkan conditional rendering doesn't apply to transfer
            // operations. Select the queue-ordered game copy in a draw.
            const auto step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            auto gpu = f.views->GetGPUDescriptorHandleForHeapStart();
            gpu.ptr += 3 * step;
            cpu.ptr += step;
            view(device.Get(), back.Get(), d.Format, cpu);
            cpu.ptr += step;
            view(device.Get(), nullptr, DXGI_FORMAT_R32_FLOAT, cpu);
            cpu.ptr += step;
            view(device.Get(), delivered.Get(), d.Format, cpu);
            auto captureTarget = rtv;
            captureTarget.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            device->CreateRenderTargetView(f.colour.Get(), nullptr, captureTarget);
            transition(list, back.Get(), display, read);
            transition(list, delivered.Get(), dest, read);
            transition(list, f.colour.Get(), dest, target);
            auto select = constants;
            select.useScene = 3;
            list->OMSetRenderTargets(1, &captureTarget, FALSE, nullptr);
            list->SetGraphicsRootDescriptorTable(0, gpu);
            list->SetGraphicsRoot32BitConstants(1, 10, &select, 0);
            list->DrawInstanced(3, 1, 0, 0);
            transition(list, f.colour.Get(), target, dest);
            transition(list, delivered.Get(), read, dest);
            transition(list, back.Get(), read, hold ? display : target);
        } else {
            transition(list, back.Get(), display, source);
            copy(list, f.colour.Get(), back.Get());
            transition(list, back.Get(), source, hold ? display : target);
        }
#ifdef LOCAL_DLSSNR
        if (f.capturedClean) {
            // Capture both the selected scene and its GPU validity bit
            // before the next eye overwrites the shared input.
            list->CopyBufferRegion(f.cleanFlag.Get(), 0, marker.flag.Get(), 4, 4);
            const auto step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            auto dst = f.views->GetCPUDescriptorHandleForHeapStart();
            auto gpu = f.views->GetGPUDescriptorHandleForHeapStart();
            dst.ptr += 6 * step;
            gpu.ptr += 6 * step;
            view(device.Get(), f.colour.Get(), d.Format, dst);
            dst.ptr += step;
            view(device.Get(), nullptr, DXGI_FORMAT_R32_FLOAT, dst);
            dst.ptr += step;
            view(device.Get(), scene.Get(), d.Format, dst);
            auto cleanTarget = rtv;
            cleanTarget.ptr += 2 * device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            device->CreateRenderTargetView(f.clean.Get(), nullptr, cleanTarget);
            constexpr auto input = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            transition(list, f.clean.Get(), input, target);
            transition(list, f.colour.Get(), dest, read);
            transition(list, scene.Get(), dest, read);
            auto select = constants;
            select.useScene = 5;
            list->OMSetRenderTargets(1, &cleanTarget, FALSE, nullptr);
            list->SetGraphicsRootDescriptorTable(0, gpu);
            list->SetGraphicsRoot32BitConstants(1, 10, &select, 0);
            list->DrawInstanced(3, 1, 0, 0);
            transition(list, f.clean.Get(), target, input);
            transition(list, f.colour.Get(), read, dest);
            transition(list, scene.Get(), read, dest);
        }
#endif
        auto colours = [&](D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
            if (hold) return;
            if (paired) {
                transition(list, f.firstEye.Get(), before, after);
                transition(list, f.secondEye.Get(), before, after);
            } else transition(list, f.colour.Get(), before, after);
        };
        colours(dest, read);
        if (active) transition(list, depth.Get(), dest, read);
        if (useScene) transition(list, f.scene.Get(), dest, read);

        if (!hold) list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->SetGraphicsRootDescriptorTable(0, f.views->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRoot32BitConstants(1, 10, &constants, 0);
        if (!hold) list->DrawInstanced(3, 1, 0, 0);

        list->CopyBufferRegion(f.readback.Get(), 0, marker.flag.Get(), 0, trace ? 24 : 8);
        transition(list, marker.flag.Get(), markerRead, dest);
        marker.write(list, false);
        marker.write(list, false, 4);
        if (trace) marker.write(list, false, 16);
        if (trace) marker.write(list, false, 20);
        if (camera || neural) {
            marker.write(list, false, 24);
            marker.write(list, false, 28);
        }
        if (active) transition(list, depth.Get(), read, dest);
        if (useScene) transition(list, f.scene.Get(), read, dest);
        colours(read, dest);
        if (!hold) {
#ifdef QUIVER_PAIR_BURST
            if (paired) burst::stamp(list, rtv, w, h, output.pair, output.swap, 0);
            if (camera && burst::requested(serial)) {
                transition(list, back.Get(), target, source);
                f.shot.record(device.Get(), list, back.Get(), serial);
                transition(list, back.Get(), source, display);
            } else
#endif
                transition(list, back.Get(), target, display);
        }
        if (timing) f.timer.stop(list);
        if (serial == 0) modLog("stereo: closing and submitting command list");
        if (!ok(list->Close(), "close command list")) return false;
        ID3D12CommandList* lists[]{list};
        queue->ExecuteCommandLists(1, lists);
        f.sampled = true;
        f.newPair = output.action == Action::pair;
        f.expected = camera ? *camera : eyes::Frame{};
        f.traceSerial = serial;
        f.traceBuffer = bufferIndex;
        sceneBound = useScene;
        latestDepth.store(!camera && hadDepth, std::memory_order_relaxed);
        if (camera) {
            result.paired = paired;
            result.held = hold;
            ++cameraFrames;
            pairs += output.action == Action::pair;
            repeats += output.action == Action::repeat;
            flats += output.action == Action::flat;
            held += hold;
            if (trace || cameraFrames <= 12 || (cameraFrames <= 600 && paired && pairs <= 6) ||
                cameraFrames % 600 == 0)
                modLog("stereo: camera serial=%llu frame=%llu pair=%llu eye=%u reset=%u action=%s left=%llu right=%llu swap=%u held=%u requested=%u",
                       serial, camera->number, camera->pair, camera->eye, unsigned(camera->reset),
                       output.action == Action::pair ? "pair" : paired ? "repeat" : "flat",
                       output.left, output.right, unsigned(output.swap), unsigned(hold), unsigned(camera->swap));
            if (cameraFrames % 600 == 0) {
                modLog("stereo: camera frames=600 pairs=%u repeats=%u flat=%u held=%u",
                       pairs, repeats, flats, held);
                pairs = repeats = flats = held = 0;
            }
        }
        depthFrames += unsigned(hadDepth);
        if (serial == 0 || (serial + 1) % 600 == 0) {
            modLog("stereo: %s %ux%u format=%u frame=%llu depth=%u depthFrames=%u recordings=%u overlaps=%u sep=%.4f convergence=%.3f swap=%u",
                   neural && !camera ? "NR mono" : "HSBS", w, h, unsigned(d.Format), serial, unsigned(hadDepth), depthFrames,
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

void captureFinal(game_buffer::List* list, ID3D12Resource* back, UINT index, game_buffer::Barriers original) {
    Guard guard;
    auto& r = renderer();
    if (!r.following || !r.delivered || r.failed) return;
    auto d = back->GetDesc(), s = r.delivered->GetDesc();
    if (d.Width != s.Width || d.Height != s.Height || d.Format != s.Format) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {back, 0, display, source};
    original(list, 1, &b);
    copy(list, r.delivered.Get(), back);
    r.colourRecorded = true;
    r.marker.write(list, true, 24);
    if (r.trace) list->CopyBufferRegion(r.marker.flag.Get(), 20, r.marker.words.Get(), index * 4, 4);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    original(list, 1, &b);
}

void captureScene(hud::List* list, ID3D12Resource* scene, hud::Barriers original,
                  D3D12_RESOURCE_STATES before) {
    Guard guard;
    auto& r = renderer();
    if ((!r.active && !r.neural) || !r.scene || r.failed) return;
    auto d = scene->GetDesc();
    auto s = r.scene->GetDesc();
    if (d.Width != s.Width || d.Height != s.Height || d.Format != s.Format) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {scene, 0, before, source};
    original(list, 1, &b);
    copy(list, r.scene.Get(), scene);
    r.colourRecorded = true;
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
    } else if (r.device != device) {
        // Never submit old lists or resources to a replacement device.
        // Keep them alive if the previous device has outstanding work.
        r.stopCapture();
        r.failed = true;
        modLog("stereo: changed device, suspending composition");
    }
}

void colorSpace(DXGI_COLOR_SPACE_TYPE value) {
    sdr.store(value == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, std::memory_order_relaxed);
}

void tag(ID3D12GraphicsCommandList* list, const eyes::Frame& frame, int sign) {
    if (!traceEnabled() || !frame.stereo || !list ||
        list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    Guard guard;
    auto& r = renderer();
    if (!r.ready(list)) return;
    auto write = [&](UINT offset, UINT value) {
        list->CopyBufferRegion(r.marker.flag.Get(), offset, r.marker.words.Get(), (value & 65535u) * 4, 4);
    };
    write(8, UINT(frame.number));
    write(12, UINT(frame.number >> 16));
    write(16, 8 | (UINT(sign + 1) << 1) | frame.eye);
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
                    inverted ? farInv : nearInv, 0, 0, 0, 0};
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

Presentation present(IDXGISwapChain* chain, ID3D12CommandQueue* queue, float separation,
                     float convergence, bool swapEyes, const eyes::Frame* camera, bool mayHold) {
    if (!chain || !queue || queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return {};
    Guard guard;
    auto& r = renderer();
    Frame& f = r.frame();
#ifdef LOCAL_DLSSNR
    r.neural = (camera || !(separation > 0)) && fg::neuralRequested();
#endif
    if (!camera || !(separation > 0)) {
        r.pairing.clear();
        if (!r.neural) {
            r.following = false;
            game_buffer::enabled.store(false, std::memory_order_relaxed);
        }
    }
    if (camera || !(separation > 0)) {
        if (!r.neural) hud::disable();
#ifdef QUIVER_NATIVE_DEPTH
        native_depth::disable();
#endif
        latestDepth.store(false, std::memory_order_relaxed);
        r.active = false;
        if (!r.neural) r.sceneBound = false;
        if (!r.neural && !(separation > 0) && !r.recorded && !r.colourRecorded) return {};
    }
    if (r.serial == 0) modLog("stereo: first Present chain=%p queue=%p", chain, queue);
    if (!r.ready(queue) || !r.bindQueue(queue) || !r.complete(f.submitted)) {
        r.pairing.clear();
        return {};
    }
    f.depth = r.depth;
    // These references belong to the game's command list, which may
    // have recorded against the previous size before a resize. render()
    // binds a distinct set of references for its own submission.
    f.recordedFinal = r.colourRecorded ? r.delivered : nullptr;
    f.recordedScene = r.colourRecorded ? r.scene : nullptr;
#ifdef QUIVER_PAIR_BURST
    f.shot.save();
#endif
    Presentation result{};
    const bool submitted = (separation > 0 || r.neural) &&
        r.render(chain, queue, std::min(0.1f, separation), convergence, swapEyes, camera, mayHold, result);
    result.packed = submitted && separation > 0;
    if (!result.packed) r.pairing.clear();
    // Even a toggle to mono can leave a depth or colour copy outstanding
    // on the game list. Fence it just like a successful composition.
    if (submitted || r.recorded || r.colourRecorded) {
        r.recorded = r.colourRecorded = false;
        f.submitted = ++r.serial;
        r.failed = !ok(queue->Signal(r.fence.Get(), f.submitted), "signal fence");
        if (r.failed) r.stopCapture();
    }
    return result;
}

bool hasDepth() {
    return latestDepth.load(std::memory_order_relaxed);
}

bool pairColors(const eyes::Frame& right, ID3D12Resource** left, ID3D12Resource** rightColor) {
    if (!left || !rightColor || !right.stereo || right.eye != 1) return false;
    Guard guard;
    auto* f = renderer().lastPair();
    if (!f || f->expected.number != right.number || f->expected.pair != right.pair ||
        f->expected.swap != right.swap) return false;
    // The references inside the frame follow display order. Frame
    // generation needs stable, independent camera order even on a swap.
    (right.swap ? f->secondEye : f->firstEye).CopyTo(left);
    (right.swap ? f->firstEye : f->secondEye).CopyTo(rightColor);
    return true;
}

#ifdef LOCAL_DLSSNR
bool neuralScene(const eyes::Frame& eye, ID3D12Resource** scene) {
    if (!scene) return false;
    Guard guard;
    auto& r = renderer();
    const UINT back = eye.stereo && !eye.eye ? 2 : 1;
    if (r.failed || !r.neural || r.serial < back) return false;
    auto& f = r.frames[(r.serial - back) % r.count];
    if (!f.capturedClean || !f.clean || f.traceSerial + back != r.serial ||
        f.expected.stereo != eye.stereo || (eye.stereo && (f.expected.number != eye.number ||
        f.expected.eye != eye.eye || f.expected.pair != eye.pair))) return false;
    f.clean.CopyTo(scene);
    return true;
}

bool blendNeural(ID3D12GraphicsCommandList* list, ID3D12Resource* native,
                 ID3D12Resource* enhanced, ID3D12Resource* output, unsigned slot,
                 float amount, int look, const eyes::Frame& eye) {
    constexpr UINT slots = 6;
    if (!list || !native || !enhanced || !output || output == enhanced || output == native ||
        slot >= slots || !std::isfinite(amount)) return false;
    Guard guard;
    auto& r = renderer();
    if (r.failed || !r.device || !r.marker.words || !r.serial) return false;
    auto* dev = r.device.Get();
    const auto d = output->GetDesc();
    if (!(d.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) ||
        (d.Format != DXGI_FORMAT_R8G8B8A8_UNORM && d.Format != DXGI_FORMAT_R10G10B10A2_UNORM))
        return false;
    auto compatible = [&](ID3D12Resource* image) {
        auto a = image->GetDesc();
        return a.Width == d.Width && a.Height == d.Height && a.Format == d.Format &&
               a.SampleDesc.Count == 1 && !(a.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    };
    if (!compatible(native) || !compatible(enhanced)) return false;
    struct BlendPipeline {
        ComPtr<ID3D12RootSignature> root;
        ComPtr<ID3D12PipelineState> pso;
        ComPtr<ID3D12DescriptorHeap> heap;
        Texture scene[slots], flag[slots];
#ifdef QUIVER_PAIR_BURST
        burst::Comparison comparisons[slots];
#endif
    };
    static auto& b = *new BlendPipeline;
    if (!b.root) {
        D3D12_DESCRIPTOR_RANGE ranges[]{
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 0, 0, 0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 3}};
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable = {2, ranges};
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants = {0, 0, 3};
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[2].Descriptor = {3, 0};
        D3D12_ROOT_SIGNATURE_DESC rs{3, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob;
        auto serialize = std::bit_cast<decltype(&D3D12SerializeRootSignature)>(
            GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12SerializeRootSignature"));
        if (!serialize || !ok(serialize(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr),
                               "serialize NR blend signature") ||
            !ok(dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                         IID_PPV_ARGS(&b.root)), "NR blend root")) return false;
    }
    if (!b.pso) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = b.root.Get();
        desc.CS = {neural_cs, sizeof(neural_cs)};
        if (!ok(dev->CreateComputePipelineState(&desc, IID_PPV_ARGS(&b.pso)), "NR blend PSO")) return false;
    }
    constexpr auto type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    D3D12_DESCRIPTOR_HEAP_DESC heap{type, slots * 4, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (!b.heap && !ok(dev->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&b.heap)), "NR heap")) return false;
    const UINT back = eye.stereo && !eye.eye ? 2 : 1;
    if (r.serial < back) return false;
    auto& f = r.frames[(r.serial - back) % r.count];
    if (f.traceSerial + back != r.serial || f.expected.stereo != eye.stereo ||
        (eye.stereo && (f.expected.number != eye.number || f.expected.pair != eye.pair ||
                        f.expected.eye != eye.eye || f.colour.Get() != native))) return false;
    const bool protect = f.capturedClean && f.clean && f.cleanFlag && compatible(f.clean.Get());
    // Slots retire on the NGX fence, independently of the presenter ring.
    b.scene[slot] = protect ? f.clean : nullptr;
    b.flag[slot] = protect ? f.cleanFlag : nullptr;
    const auto step = dev->GetDescriptorHandleIncrementSize(type);
    auto cpu = b.heap->GetCPUDescriptorHandleForHeapStart();
    auto gpu = b.heap->GetGPUDescriptorHandleForHeapStart();
    cpu.ptr += slot * 4 * step;
    gpu.ptr += slot * 4 * step;
    view(dev, native, d.Format, cpu);
    cpu.ptr += step;
    view(dev, enhanced, d.Format, cpu);
    cpu.ptr += step;
    view(dev, b.scene[slot].Get(), d.Format, cpu);
    cpu.ptr += step;
    dev->CreateUnorderedAccessView(output, nullptr, nullptr, cpu);
    constexpr auto input = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    if (protect) {
        transition(list, f.cleanFlag.Get(), display, input);
    }
    list->SetPipelineState(b.pso.Get());
    list->SetComputeRootSignature(b.root.Get());
    ID3D12DescriptorHeap* heaps[]{b.heap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetComputeRootDescriptorTable(0, gpu);
    UINT constants[]{std::bit_cast<UINT>(std::clamp(amount, 0.f, 1.f)),
                     UINT(std::clamp(look, 0, 2)), UINT(protect)};
    list->SetComputeRoot32BitConstants(1, 3, constants, 0);
    auto* flag = protect ? f.cleanFlag.Get() : r.marker.words.Get();
    list->SetComputeRootShaderResourceView(2, flag->GetGPUVirtualAddress());
    list->Dispatch((UINT(d.Width) + 15) / 16, (d.Height + 7) / 8, 1);
#ifdef QUIVER_PAIR_BURST
    // The generator retires this slot's fence before reuse. All images
    // refer to the same native render, independent of the display order.
    auto& comparison = b.comparisons[slot];
    comparison.save();
    if ((!eye.stereo || !eye.eye) && burst::compareRequested()) {
        modLog("NR comparison serial=%llu pair=%llu eye=%u amount=%.3f look=%d",
               f.traceSerial, eye.pair, eye.eye, amount, look);
        auto record = [&](unsigned i, const wchar_t* label, ID3D12Resource* image,
                          D3D12_RESOURCE_STATES state) {
            auto& shot = comparison.images[i];
            transition(list, image, state, source);
            shot.record(dev, list, image, f.traceSerial);
            if (shot.buffer) shot.name.replace(0, 4, label);
            transition(list, image, source, state);
        };
        record(0, L"native", native, input);
        record(1, L"neural", enhanced, input);
        record(2, L"blended", output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (protect && buffer(dev, comparison.valid, D3D12_HEAP_TYPE_READBACK, dest, 4)) {
            record(3, L"scene", f.clean.Get(), input);
            transition(list, flag, input, source);
            list->CopyBufferRegion(comparison.valid.Get(), 0, flag, 0, 4);
            transition(list, flag, source, input);
        }
    }
#endif
    if (protect) {
        transition(list, f.cleanFlag.Get(), input, display);
    }
    return true;
}
#else
bool neuralScene(const eyes::Frame&, ID3D12Resource**) { return false; }
bool blendNeural(ID3D12GraphicsCommandList*, ID3D12Resource*, ID3D12Resource*, ID3D12Resource*,
                 unsigned, float, int, const eyes::Frame&) { return false; }
#endif

bool packGenerated(ID3D12GraphicsCommandList* list, ID3D12Resource* left,
                   ID3D12Resource* right, ID3D12Resource* physical, bool swap,
                   unsigned slot, unsigned interpolation) {
    if (!list || !left || !right || !physical || left == right || left == physical ||
        right == physical || slot >= Renderer::generatedSlots || interpolation > 5 ||
        list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
    Guard guard;
    auto& r = renderer();
    auto* pair = r.lastPair();
    if (!pair || swap != pair->expected.swap) return false;
    auto d = physical->GetDesc();
    if (d.Format != r.format || d.SampleDesc.Count != 1 ||
        !(d.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return false;
    for (auto* image : {left, right}) {
        auto s = image->GetDesc();
        if (s.Width != d.Width || s.Height != d.Height || s.Format != d.Format ||
            s.SampleDesc.Count != 1 || (s.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) return false;
    }
    UINT own = 1;
    if (FAILED(list->SetPrivateData(game_buffer::indexKey, sizeof(own), &own))) return false;
    auto* dev = r.device.Get();
    D3D12_DESCRIPTOR_HEAP_DESC h{};
    h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    h.NumDescriptors = Renderer::generatedSlots;
    if (!r.generatedTargets && !ok(dev->CreateDescriptorHeap(&h, IID_PPV_ARGS(&r.generatedTargets)),
                                    "generated target heap")) return false;
    h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    h.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    h.NumDescriptors *= 3;
    if (!r.generatedViews && !ok(dev->CreateDescriptorHeap(&h, IID_PPV_ARGS(&r.generatedViews)),
                                  "generated image heap")) return false;
    auto rtv = r.generatedTargets->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += slot * dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    dev->CreateRenderTargetView(physical, nullptr, rtv);
    const auto step = dev->GetDescriptorHandleIncrementSize(h.Type);
    auto cpu = r.generatedViews->GetCPUDescriptorHandleForHeapStart();
    auto gpu = r.generatedViews->GetGPUDescriptorHandleForHeapStart();
    cpu.ptr += 3 * slot * step;
    gpu.ptr += 3 * slot * step;
    view(dev, swap ? right : left, d.Format, cpu);
    cpu.ptr += step;
    view(dev, nullptr, DXGI_FORMAT_R32_FLOAT, cpu);
    cpu.ptr += step;
    view(dev, swap ? left : right, d.Format, cpu);
    const UINT w = UINT(d.Width), ht = d.Height;
    D3D12_VIEWPORT viewport{0, 0, float(w), float(ht), 0, 1};
    D3D12_RECT rect{0, 0, LONG(w), LONG(ht)};
    Projection constants{};
    constants.invWidth = 1.f / w;
    constants.invHeight = 1.f / ht;
    constants.useScene = 2;
    constexpr auto generated = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    transition(list, physical, display, target);
    transition(list, left, generated, read);
    transition(list, right, generated, read);
    // The caller owns this submission's fence. A resize may change the
    // format before the normal compositor slot is used again.
    r.generatedPipelines[slot] = r.pso;
    list->SetPipelineState(r.generatedPipelines[slot].Get());
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &rect);
    list->SetGraphicsRootSignature(r.root.Get());
    ID3D12DescriptorHeap* heaps[]{r.generatedViews.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootDescriptorTable(0, gpu);
    list->SetGraphicsRoot32BitConstants(1, 10, &constants, 0);
    // The camera branch ignores freshness. Bind the immutable upload
    // buffer to satisfy the root signature without touching live flags.
    list->SetGraphicsRootShaderResourceView(2, r.marker.words->GetGPUVirtualAddress());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    list->DrawInstanced(3, 1, 0, 0);
#ifdef QUIVER_PAIR_BURST
    burst::stamp(list, rtv, w, ht, pair->expected.pair, swap, interpolation);
#endif
    transition(list, left, read, generated);
    transition(list, right, read, generated);
    transition(list, physical, target, display);
    return true;
}

void resize() {
    Guard guard;
#ifdef QUIVER_NATIVE_DEPTH
    native_depth::disable();
#endif
    auto& r = renderer();
    r.stopCapture();
    if (r.failed || !r.complete(r.serial)) {
        modLog("stereo: retaining in-flight images on resize");
        return;
    }
    // Drop the old resolution before DXGI allocates the new swapchain,
    // including when stereo has been switched off. A game list can be
    // recorded ahead of Present, so keep its capture targets pinned.
    for (auto& f : r.frames) {
        f.firstEye.Reset();
        f.secondEye.Reset();
        f.colour.Reset();
        f.depth.Reset();
        f.scene.Reset();
        f.delivered.Reset();
        f.recordedScene.Reset();
        f.recordedFinal.Reset();
#ifdef LOCAL_DLSSNR
        f.clean.Reset();
        f.cleanFlag.Reset();
        f.capturedClean = false;
#endif
    }
    if (!r.recorded) r.depth.Reset();
    if (!r.colourRecorded) {
        r.scene.Reset();
        r.delivered.Reset();
    }
    if (!r.recorded && !r.colourRecorded) r.submissionQueue.Reset();
}
}
