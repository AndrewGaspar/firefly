#include "fg.h"
#include "fg_metrics.h"
#include "dlss.h"

#include "log.h"
#include "graphics.h"
#include "ngx.h"
#include "neural.h"
#include "settings.h"

#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <charconv>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>

namespace fg {
namespace {
using Microsoft::WRL::ComPtr;
using Texture = ComPtr<ID3D12Resource>;
using List = ID3D12GraphicsCommandList;
using State = D3D12_RESOURCE_STATES;
using Clock = std::chrono::steady_clock;
constexpr State read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr State write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr State source = D3D12_RESOURCE_STATE_COPY_SOURCE;
constexpr State dest = D3D12_RESOURCE_STATE_COPY_DEST;
constexpr State display = D3D12_RESOURCE_STATE_PRESENT;
constexpr UINT frameGeneration = 11;
constexpr bool firefly = std::string_view(MOD_ID) == "firefly";

// Read once at launch so a handle always belongs to the same feature.
// Mode 1 measures an offscreen result. Mode 2 copies it to the real buffer.
bool isolated();

int testMode() {
    static int mode = [] {
        if (!isolated()) return 0;
        wchar_t value[2]{};
        if (GetEnvironmentVariableW(firefly ? L"FIREFLY_DLSSNR" : L"JACKSON_DLSSNR", value, 2) != 1) return 0;
        return value[0] == L'1' ? 1 : value[0] == L'2' ? 2 : 0;
    }();
    return mode;
}

int neuralMode() {
    static const int mode = [] {
        if (int labMode = testMode()) return labMode;
        return neuralAllowed() && !(firefly && settings::get().prepareMfg) ? 2 : 0;
    }();
    return mode;
}

const char* label() { return neuralMode() ? "DLSS-NR" : "DLSS-G"; }

struct Camera {
    float matrices[5][16], jitter[2], scale[2], pinhole[2], basis[4][3];
    float nearZ, farZ, fov, aspect, invalid;
    unsigned char inverted, motion, is3D, reset, paused, ortho, dilated, jittered;
};
static_assert(offsetof(Camera, inverted) == 412 && sizeof(Camera) == 420);
struct Tag {
    Texture resource;
    State state{};
    UINT width{}, height{}, view{};
};
struct Format {
    UINT width{}, height{}, rw{}, rh{};
    DXGI_FORMAT format{};
    bool operator==(const Format&) const = default;
};

void transition(List* list, ID3D12Resource* r, State from, State to) {
    if (from == to) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {r, 0, from, to};
    list->ResourceBarrier(1, &b);
}

bool ensure(ID3D12Device* dev, Texture& texture, UINT width, UINT height, DXGI_FORMAT format, State initial) {
    if (texture) {
        auto d = texture->GetDesc();
        if (d.Width == width && d.Height == height && d.Format == format) return true;
    }
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = width;
    d.Height = height;
    d.Format = format;
    d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    if (initial == write) d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    return SUCCEEDED(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, initial, nullptr,
                                                   IID_PPV_ARGS(&texture)));
}

void copyGuide(List* list, const Tag& tag, ID3D12Resource* output) {
    transition(list, tag.resource.Get(), tag.state, source);
    transition(list, output, read, dest);
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = output;
    from.pResource = tag.resource.Get();
    to.Type = from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    transition(list, output, dest, read);
    transition(list, tag.resource.Get(), source, tag.state);
}

void copyBack(List* list, ID3D12Resource* from, State state, ID3D12Resource* to) {
    transition(list, from, state, source);
    transition(list, to, display, dest);
    list->CopyResource(to, from);
    transition(list, to, dest, display);
    transition(list, from, source, state);
}

struct Frame {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    Texture depth, motion, real, generated[5];
    neural::Timer timer;
    metrics::Patches patches;
    Camera camera{};
    UINT rw{}, rh{};
    UINT64 serial{};
    // id runs from recording until the present thread has signalled reuse.
    UINT64 id{}, order{};
    ComPtr<ID3D12CommandQueue> owner;

    bool prepare(ID3D12Device* device) {
        if (!allocator && FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                                IID_PPV_ARGS(&allocator)))) return false;
        if (!list) return SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
            allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
        return SUCCEEDED(allocator->Reset()) && next();
    }
    bool next() { return SUCCEEDED(list->Reset(allocator.Get(), nullptr)); }
    bool submit(ID3D12CommandQueue* q) {
        if (FAILED(list->Close())) return false;
        ID3D12CommandList* lists[] = {list.Get()};
        q->ExecuteCommandLists(1, lists);
        return true;
    }
};

std::atomic<bool> failed;
std::atomic<bool> proxyReady;
std::atomic<bool> sdr{true}, compatiblePresent, syncRequested, neuralSupported, neuralVisible;
std::atomic<UINT> limit;
std::atomic<float> measured;
std::atomic<UINT> pendingDrops, busyDrops, lockDrops;

// Optional cap in physical presents/sec. Schedule from Present *entry*, so
// time blocked in DXGI counts toward the interval. Do not catch up a missed
// deadline by issuing a burst. Leave history resets and loading screens alone.
struct Pacer {
    Clock::time_point previous{};
    UINT intervals{}, late{};
    double sumMs{}, sumSquares{};
    int hz{};
    void configure(int cap) {
        static const int labRate = [] {
            if (!isolated()) return 0;
            char value[8]{};
            DWORD n = GetEnvironmentVariableA("FIREFLY_FG_HZ", value, sizeof value);
            if (!n || n >= sizeof value) return 0;
            int rate{};
            auto [end, error] = std::from_chars(value, value + n, rate);
            if (error != std::errc{} || end != value + n || rate < 60 || rate > 480) return 0;
            return rate;
        }();
        if (cap == 0) cap = labRate;
        if (cap < 60 || cap > 480) cap = 0;
        if (hz == cap) return;
        *this = {};
        hz = cap;
        modLog("Firefly DLSS-G cap=%d Hz", hz);
    }
    void present() {
        using namespace std::chrono;
        if (!hz && !metrics::requested()) return;
        auto now = Clock::now();
        if (previous != Clock::time_point{} && now - previous < milliseconds(80)) {
            if (hz) {
                const auto due = previous + nanoseconds(1000000000 / hz);
                while (now < due) {
                    const auto us = duration_cast<microseconds>(due - now).count();
                    if (us >= 1600) Sleep(DWORD((us - 600) / 1000));
                    else if (us >= 150) SwitchToThread();
                    else YieldProcessor();
                    now = Clock::now();
                }
            }
            const double ms = duration<double, std::milli>(now - previous).count();
            sumMs += ms;
            sumSquares += ms * ms;
            if (hz && ms * hz > 1500.) ++late;
            if (++intervals == 600) {
                auto mean = sumMs / intervals;
                auto sigma = std::sqrt(std::max(0., sumSquares / intervals - mean * mean));
                modLog(MOD_NAME " DLSS-G pacing targetHz=%d callsHz=%.1f meanMs=%.3f stddevMs=%.3f late=%u",
                       hz, 1000. / mean, mean, sigma, late);
                intervals = late = 0;
                sumMs = sumSquares = 0;
            }
        }
        previous = now;
    }
};

struct Generator {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12Fence> fence;
    Frame frames[3];
    Pacer pacer;
    UINT64 serial{}, realCount{}, extraCount{};
    ngx::Api api{};
    ngx::Params params, creation;
    void* handle{};
    Format previous{}, pendingFormat{};
    UINT stableFrames{};
    UINT maximum{}, samples{};
    double totalMs{};
    UINT gaps{}, window{};
    UINT64 windowStart{};
    bool reset = true, warnedUnstable{};
    Clock::time_point last{};

    // Workers can record more than one evaluation before a queue submission.
    // Slot IDs protect unsubmitted and currently rendering work. Fences
    // protect completed CPU submissions still in use by the GPU.
    Frame* reserve() {
        Frame* oldest{};
        for (auto& f : frames)
            if (!f.id && (!oldest || f.serial < oldest->serial)) oldest = &f;
        if (!oldest) { ++pendingDrops; return nullptr; }
        if (oldest->serial && fence->GetCompletedValue() < oldest->serial) {
            ++busyDrops;
            return nullptr;
        }
        return oldest;
    }

    Frame* submittedFrame() {
        Frame* oldest{};
        for (auto& f : frames)
            if (f.owner && (!oldest || f.order < oldest->order)) oldest = &f;
        return oldest;
    }

    void observe() {
        if (++window < 30) return;
        measured = 1.f + float(extraCount - windowStart) / window;
        windowStart = extraCount;
        window = 0;
    }

    bool stop(const char* where) {
        if (!failed.exchange(true)) modLog(MOD_NAME " %s suspended at %s", label(), where);
        return false;
    }
    bool stable(const Format& format) {
        // Recreating an NGX feature can stall the presentation thread for
        // over a second. If a game changes its render extent under a live
        // handle, wait for a stable size before rebuilding.
        if (!handle || format == previous) {
            stableFrames = 0;
            return true;
        }
        if (!std::exchange(warnedUnstable, true))
            modLog(MOD_NAME " %s waiting for stable resolution, use fixed-quality DLSS", label());
        if (pendingFormat != format) {
            pendingFormat = format;
            stableFrames = 0;
        }
        reset = true;
        neuralVisible = false;
        return ++stableFrames >= 30;
    }
    bool wait(UINT64 value) {
        if (!value) return true;
        auto end = Clock::now() + std::chrono::milliseconds(500);
        while (Clock::now() < end) {
            auto done = fence->GetCompletedValue();
            if (done == UINT64_MAX) break;
            if (done >= value) return true;
            Sleep(1);
        }
        return stop("fence");
    }
    bool start() {
        if (params.object) return true;
        ngx::Params caps;
        if (!api.resolve() || api.caps(&caps.object) != 1 || !caps.object) return stop("NGX capability query");
        auto available = caps.available(neuralMode() ? "DLSSNR.Available" : "FrameGeneration.Available");
        if (!neuralMode()) {
            maximum = std::clamp(caps.limit("DLSSG.MultiFrameCountMax"), 1u, 5u);
            limit = available == 1 ? maximum + 1 : 0;
        }
        api.destroy(caps.object);
        modLog(MOD_NAME " %s available=%d maxGenerated=%u", label(), available, maximum);
        if (available != 1) return stop("feature unavailable");
        if (api.alloc(&creation.object) != 1 || api.alloc(&params.object) != 1) return stop("parameter allocation");
        return true;
    }

    bool create(Frame& f, ID3D12CommandQueue* queue, const Format& format) {
        if (handle && previous == format) return true;
        if (!wait(serial)) return false;
        if (handle) api.release(std::exchange(handle, nullptr));
        creation.number("CreationNodeMask", 1);
        creation.number("VisibilityNodeMask", 1);
        if (neuralMode()) {
            neural::configure(creation, format.width, format.height);
        } else {
            creation.number("Width", format.width);
            creation.number("Height", format.height);
            creation.number("DLSSG.Width", format.width);
            creation.number("DLSSG.Height", format.height);
            creation.number("DLSSG.InternalWidth", format.rw);
            creation.number("DLSSG.InternalHeight", format.rh);
            creation.number("DLSSG.BackbufferFormat", format.format);
            creation.number("DLSSG.MultiFrameCount", maximum);
            creation.number("DLSSG.DynamicResolution", 0);
        }
        const UINT feature = neuralMode() ? neural::feature : frameGeneration;
        UINT result = api.create(f.list.Get(), feature, creation.object, &handle);
        modLog(MOD_NAME " %s create %ux%u -> %ux%u fmt=%u result=0x%x", label(), format.rw, format.rh,
               format.width, format.height, format.format, result);
        if (!f.submit(queue)) return stop("creation submission");
        modLog(MOD_NAME " %s creation submitted", label());
        if (FAILED(queue->Signal(fence.Get(), ++serial))) return stop("creation signal");
        f.serial = serial;
        if (!wait(serial) || result != 1 || !handle || !f.next()) return stop("feature creation");
        modLog(MOD_NAME " %s creation completed", label());
        previous = format;
        reset = true;
        return true;
    }

    void inputs(Frame& f, UINT count) {
        auto& c = f.camera;
        const auto& p = params;
        p.resource("DLSSG.Backbuffer", f.real.Get());
        p.resource("DLSSG.MVecs", f.motion.Get());
        p.resource("DLSSG.Depth", f.depth.Get());
        p.number("DLSSG.MultiFrameCount", count);
        p.serial("DLSSG.BackbufferFrameID", realCount);
        p.number("DLSSG.DepthInverted", c.inverted == 1);
        p.number("DLSSG.CameraMotionIncluded", c.motion == 1);
        p.number("DLSSG.Reset", reset);
        p.number("DLSSG.MvecDilated", c.dilated == 1);
        p.number("DLSSG.MvecJittered", c.jittered == 1);
        p.number("DLSSG.OrthoProjection", 0);
        p.number("DLSSG.ColorBuffersHDR", 0);
        p.number("DLSSG.NotRenderingGameFrames", 0);
        p.real("DLSSG.CameraNear", c.nearZ);
        p.real("DLSSG.CameraFar", c.farZ);
        p.real("DLSSG.CameraFOV", c.fov);
        p.real("DLSSG.CameraAspectRatio", float(previous.width) / previous.height);
        p.real("DLSSG.MvecScaleX", c.scale[0] * f.rw);
        p.real("DLSSG.MvecScaleY", c.scale[1] * f.rh);
        p.real("DLSSG.JitterOffsetX", c.jitter[0]);
        p.real("DLSSG.JitterOffsetY", c.jitter[1]);
        p.real("DLSSG.CameraPinholeOffsetX", c.pinhole[0]);
        p.real("DLSSG.CameraPinholeOffsetY", c.pinhole[1]);
        p.real("DLSSG.MvecInvalidValue", c.invalid);
        p.real("DLSSG.MinRelativeLinearDepthObjectSeparation", 40.f);
        const char* matrices[] = {"DLSSG.CameraViewToClip", "DLSSG.ClipToCameraView", "DLSSG.ClipToLensClip",
                                  "DLSSG.ClipToPrevClip", "DLSSG.PrevClipToClip"};
        for (unsigned i = 0; i < std::size(matrices); ++i) p.ptr(matrices[i], c.matrices[i]);
        const char* vectors[][3] = {{"DLSSG.CameraPosX", "DLSSG.CameraPosY", "DLSSG.CameraPosZ"},
            {"DLSSG.CameraUpX", "DLSSG.CameraUpY", "DLSSG.CameraUpZ"},
            {"DLSSG.CameraRightX", "DLSSG.CameraRightY", "DLSSG.CameraRightZ"},
            {"DLSSG.CameraFwdX", "DLSSG.CameraFwdY", "DLSSG.CameraFwdZ"}};
        for (unsigned i = 0; i < std::size(vectors); ++i)
            for (unsigned j = 0; j < 3; ++j) p.real(vectors[i][j], c.basis[i][j]);
        p.number("DLSSG.MVecsSubrectWidth", f.rw);
        p.number("DLSSG.MVecsSubrectHeight", f.rh);
        p.number("DLSSG.DepthSubrectWidth", f.rw);
        p.number("DLSSG.DepthSubrectHeight", f.rh);
        p.number("DLSSG.InputBackbufferSubrectWidth", previous.width);
        p.number("DLSSG.InputBackbufferSubrectHeight", previous.height);
        p.number("DLSSG.OutputInterpolatedSubrectWidth", previous.width);
        p.number("DLSSG.OutputInterpolatedSubrectHeight", previous.height);
    }

    void sample(Frame& f, UINT count) {
        if (!metrics::requested() || previous.width < 2 * metrics::Patches::width ||
            previous.height < 2 * metrics::Patches::height || (realCount % 120 != 20 && realCount != 4) ||
            !f.patches.prepare(device.Get(), previous.format, count)) return;
        auto* list = f.list.Get();
        for (UINT i = 0; i <= count; ++i) {
            auto* image = i ? f.generated[i - 1].Get() : f.real.Get();
            auto initial = i ? write : read;
            transition(list, image, initial, source);
            f.patches.sample(list, image, i);
            transition(list, image, source, initial);
        }
    }

    void infer(Frame& f, ID3D12Resource* back, ID3D12CommandQueue* q) {
        if (!f.timer.init(device.Get(), q)) { stop("timestamp allocation"); return; }
        double ms = f.timer.milliseconds();
        if (ms >= 0) {
            totalMs += ms;
            if (++samples <= 3 || samples % 120 == 0)
                modLog(MOD_NAME " DLSS-NR samples=%u gpuMs=%.3f meanMs=%.3f visible=%d", samples, ms,
                       totalMs / samples, int(neuralMode() == 2));
        }
        auto* output = f.generated[0].Get();
        neural::parameters(params, previous.width, previous.height, f.rw, f.rh, f.real.Get(), output,
                           f.depth.Get(), f.motion.Get(), f.camera.scale, f.camera.jitter,
                           f.camera.inverted == 1, reset);
        auto* list = f.list.Get();
        f.timer.start(list);
        UINT result = api.evaluate(list, handle, params.object, nullptr);
        if (realCount == 1 || result != 1)
            modLog(MOD_NAME " DLSS-NR evaluation result=%#x", result);
        if (result != 1) {
            list->Close();
            stop("evaluation");
            return;
        }
        f.timer.stop(list);
        sample(f, 1);
        if (neuralMode() == 2) copyBack(list, output, write, back);
        if (!f.submit(q)) stop("inference submission");
        else neuralVisible = neuralMode() == 2;
        reset = false;
    }

    void render(Frame& f, IDXGISwapChain* chain, ID3D12CommandQueue* q,
                UINT interval, UINT flags, Present original, UINT count, bool virtualBuffers) {
        ComPtr<IDXGISwapChain3> swap;
        Texture back;
        if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&swap))) ||
            FAILED(swap->GetBuffer(swap->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back)))) {
            stop("back buffer");
            return;
        }
        DXGI_SWAP_CHAIN_DESC1 desc{};
        if (FAILED(swap->GetDesc1(&desc)) || !desc.BufferCount) return;
        // The game uses frame % 3 during play. Only a fully virtualized
        // chain can tolerate interrupted sequences of extra presents.
        if (!virtualBuffers && count) {
            reset = true;
            return;
        }
        auto d = back->GetDesc();
        if (d.Format != DXGI_FORMAT_R8G8B8A8_UNORM && d.Format != DXGI_FORMAT_R10G10B10A2_UNORM) {
            stop("unsupported format");
            return;
        }
        const Format format{UINT(d.Width), d.Height, f.rw, f.rh, d.Format};
        if (!stable(format) || !start()) return;
        if (count > maximum) {
            reset = true;
            return;
        }
        if (!ensure(device.Get(), f.real, format.width, format.height, d.Format, read) ||
            !f.prepare(device.Get())) {
            stop("output allocation");
            return;
        }
        for (UINT i = 0; i < std::max(count, 1u); ++i) {
            if (!ensure(device.Get(), f.generated[i], format.width, format.height, d.Format, write)) {
                stop("generated allocation");
                return;
            }
        }
        f.patches.report();
        if (!create(f, q, format)) return;
        auto now = Clock::now();
        auto period = now - last;
        last = now;
        if (period > std::chrono::milliseconds(80) || f.camera.reset == 1) reset = true;
        ++realCount;
        if (realCount == 1) modLog(MOD_NAME " %s preparing first evaluation", label());
        auto* list = f.list.Get();
        transition(list, back.Get(), display, source);
        transition(list, f.real.Get(), read, dest);
        list->CopyResource(f.real.Get(), back.Get());
        transition(list, back.Get(), source, display);
        transition(list, f.real.Get(), dest, read);

        if (neuralMode()) { infer(f, back.Get(), q); return; }
        pacer.configure(interval ? -1 : settings::get().mfgHz);
        inputs(f, count);
        // Keep the real frame aside while Present advances the swapchain.
        // Warm the motion history without showing generated images after cuts.
        bool changed = false, interrupted = false;
        for (UINT i = 1; i <= count; ++i) {
            params.number("DLSSG.MultiFrameIndex", i);
            params.resource("DLSSG.OutputInterpolated", f.generated[i - 1].Get());
            if (realCount == 1) modLog(MOD_NAME " DLSS-G first evaluation %u/%u", i, count);
            UINT result = api.evaluate(list, handle, params.object, nullptr);
            if (realCount == 1) modLog(MOD_NAME " DLSS-G first evaluation %u result=%#x", i, result);
            if (result != 1) {
                modLog(MOD_NAME " DLSS-G evaluation index=%u result=0x%x", i, result);
                stop("evaluation");
                // No generated frame is shown until every index succeeds.
                list->Close();
                return;
            }
        }
        if (!reset) sample(f, count);
        for (UINT i = 0; !reset && i < count; ++i) {
            copyBack(list, f.generated[i].Get(), write, back.Get());
            if (!f.submit(q)) { stop("generated submission"); return; }
            changed = true;
            pacer.present();
            HRESULT hr = original(chain, interval, flags);
            if (hr == S_OK) ++extraCount;
            if (!f.next() || FAILED(swap->GetBuffer(swap->GetCurrentBackBufferIndex(),
                                                       IID_PPV_ARGS(&back)))) {
                stop("buffer advance");
                return;
            }
            if (hr != S_OK) { interrupted = true; break; }
        }
        if (changed) copyBack(list, f.real.Get(), read, back.Get());
        if (!f.submit(q)) stop("real submission");
        else if (changed && !interrupted) pacer.present();
        else pacer.previous = {};
        if (realCount <= 3 || realCount % 300 == 0)
            modLog(MOD_NAME " DLSS-G real=%llu generated=%llu count=%u reset=%d gaps=%u pending=%u busy=%u overlap=%u",
                   realCount, extraCount, count, int(reset), gaps, pendingDrops.load(), busyDrops.load(), lockDrops.load());
        reset = interrupted;
    }

    void finish(ID3D12CommandQueue* q, Frame& f) {
        if (FAILED(q->Signal(fence.Get(), ++serial))) stop("queue signal");
        f.serial = serial;
    }
    void clear() {
        if (!wait(serial)) return;
        if (handle) api.release(std::exchange(handle, nullptr));
        if (params.object) api.destroy(std::exchange(params.object, nullptr));
        if (creation.object) api.destroy(std::exchange(creation.object, nullptr));
        auto native = device;
        *this = {};
        failed = false;
        device = std::move(native);
    }
};

std::mutex presentMutex, captureMutex, tagsMutex;
Tag guides[2];
Camera latestView;
UINT cameraViewport = UINT_MAX;
// Avoid COM teardown in DllMain during process exit under Wine.
Generator& generator() {
    static auto* g = new Generator;
    return *g;
}
constexpr GUID captureKey{0x3e4f87e5,0x969e,0x41b7,{0x8d,0x10,0x32,0x58,0x25,0xfe,0x4b,0x55}};
std::atomic<UINT> awaiting;
UINT64 nextId, nextOrder;

bool isolated() {
#ifdef LATEST_DLSS
    static const bool lab = GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) &&
                            GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0);
    return lab;
#else
    return false;
#endif
}

bool active() { return requested() || neuralMode(); }

bool enabled() {
    if (!active() || !sdr || !compatiblePresent || failed) return false;
    auto options = settings::get();
    if ((options.enabled && options.separation > 0) || !graphics::nativeFgDisabled()) return false;
    if (neuralMode()) return (testMode() || options.neural) && neuralSupported &&
                              options.mfg <= 1 && !dlss::gameFrameGenerationEnabled();
    // INI changes can bypass the live option validator. Never start
    // generation while a custom render size is pending or still applied.
    if (options.requestedMode() >= 33 || dlss::appliedScale()) return false;
    return firefly && proxyReady && options.mfg >= 2 && UINT(options.mfg) <= maxMultiplier();
}
} // namespace

bool requested() {
    static const bool enabled = [] {
        if (!firefly || neuralMode()) return false;
#ifdef LATEST_DLSS
        if (settings::get().prepareMfg) return true;
#endif
        if (!isolated()) return false;
        char value[2]{};
        return GetEnvironmentVariableA("FIREFLY_FG_PROXY", value, sizeof value) == 1 && value[0] == '1';
    }();
    return enabled;
}
bool tracking() { return active(); }
bool neuralAllowed() {
#if defined(LOCAL_DLSSNR) && defined(LATEST_DLSS)
    // This flag is set only by the explicit private build. Runtime
    // eligibility still depends on the game's own NGX capability result.
    return true;
#else
    return false;
#endif
}
void colorSpace(DXGI_COLOR_SPACE_TYPE value) {
    sdr = value == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ||
          value == DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709;
}
bool neuralAvailable() { return neuralSupported && !failed && sdr && compatiblePresent; }
bool neuralActive() { return neuralAvailable() && neuralVisible; }
bool prepared() { return proxyReady && !failed && sdr && compatiblePresent; }
const char* presentationIssue() {
    if (failed) return "Rendering path unavailable";
    if (!sdr) return "Turn off HDR";
    if (syncRequested && !compatiblePresent) return "Turn off VSync";
    return nullptr;
}
unsigned maxMultiplier() { return limit.load(); }
float presentationRatio() { return prepared() ? measured.load() : 0; }

void initialize(ID3D12CommandQueue* queue) {
    if (!active() || !queue) return;
    std::scoped_lock lock(presentMutex, captureMutex);
    auto& g = generator();
    ComPtr<ID3D12Device> device;
    if (FAILED(queue->GetDevice(IID_PPV_ARGS(&device)))) return;
    if (g.device && g.device != device) { g.stop("changed device"); return; }
    g.device = device;
}

void tag(UINT type, ID3D12Resource* resource, UINT state, UINT width, UINT height, UINT viewport) {
    if (type > 1 || !enabled()) return;
    std::lock_guard lock(tagsMutex);
    guides[type] = {resource, State(state), width, height, viewport};
}

void camera(const void* constants, UINT viewport, bool modern) {
    if (!constants || !enabled()) return;
    std::lock_guard lock(tagsMutex);
    if (modern) {
        // SL2 removed the paused flag. The prefix through reset is unchanged.
        constexpr auto prefix = offsetof(Camera, paused);
        static_assert(prefix == 416);
        const auto* bytes = static_cast<const unsigned char*>(constants);
        std::memcpy(&latestView, bytes, prefix);
        latestView.paused = 0;
        latestView.ortho = bytes[prefix];
        latestView.dilated = bytes[prefix + 1];
        latestView.jittered = bytes[prefix + 2];
    } else {
        std::memcpy(&latestView, constants, sizeof(latestView));
    }
    cameraViewport = viewport;
}

void capture(List* list, UINT viewport) {
    if ((requested() && prepared() && !limit.load()) || (neuralMode() && !neuralSupported)) {
        static std::once_flag once;
        std::call_once(once, [] {
            ngx::Api api{};
            ngx::Params caps;
            if (!api.resolve() || api.caps(&caps.object) != 1 || !caps.object) return;
            if (neuralMode()) {
                neuralSupported = caps.available("DLSSNR.Available") == 1;
                modLog(MOD_NAME " DLSS-NR supported=%d", int(neuralSupported.load()));
            } else {
                if (caps.available("FrameGeneration.Available") == 1)
                    limit = 1 + std::clamp(caps.limit("DLSSG.MultiFrameCountMax"), 1u, 5u);
                modLog("Firefly DLSS-G prepared maxMultiplier=%u", limit.load());
            }
            api.destroy(caps.object);
        });
    }
    if (!enabled()) return;
    Tag depth, mv;
    Camera view;
    {
        std::lock_guard lock(tagsMutex);
        depth = std::exchange(guides[0], {});
        mv = std::exchange(guides[1], {});
        if (cameraViewport != viewport) return;
        view = latestView;
    }
    // Recording must proceed while the previous frame's synthetic presents
    // are still in flight. Only the slot handoff takes the capture lock.
    std::unique_lock lock(captureMutex, std::try_to_lock);
    if (!lock) { ++lockDrops; return; }
    auto& g = generator();
    if (failed || !list || !depth.resource || !mv.resource ||
        depth.view != viewport || mv.view != viewport ||
        list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    auto d = depth.resource->GetDesc(), m = mv.resource->GetDesc();
    UINT width = depth.width ? depth.width : UINT(d.Width);
    UINT height = depth.height ? depth.height : d.Height;
    static bool logged;
    if (!logged) {
        modLog(MOD_NAME " %s depth %ux%u fmt=%u mv %ux%u fmt=%u scale=%g,%g motion=%u reset=%u paused=%u",
               label(), width, height, d.Format, mv.width, mv.height, m.Format, view.scale[0], view.scale[1],
               view.motion, view.reset, view.paused);
        logged = true;
    }
    if (!width || !height || width > d.Width || height > d.Height || width > m.Width || height > m.Height ||
        d.SampleDesc.Count != 1 || m.SampleDesc.Count != 1 || (mv.width && mv.width != width) ||
        (mv.height && mv.height != height) || view.paused == 1 || view.ortho == 1) return;
    Frame* slot = g.reserve();
    if (!slot) return;
    Frame& f = *slot;
    // The game's list may be a Streamline proxy. Create all private
    // resources and lists on the presenting queue's native device.
    if (!g.device) return;
    if (!g.fence && FAILED(g.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence)))) {
        g.stop("device");
        return;
    }
    DXGI_FORMAT fmt = d.Format;
    if (fmt == DXGI_FORMAT_D32_FLOAT_S8X24_UINT) fmt = DXGI_FORMAT_R32G8X24_TYPELESS;
    if (fmt == DXGI_FORMAT_D32_FLOAT) fmt = DXGI_FORMAT_R32_FLOAT;
    if (!ensure(g.device.Get(), f.depth, UINT(d.Width), d.Height, fmt, read) ||
        !ensure(g.device.Get(), f.motion, UINT(m.Width), m.Height, m.Format, read)) {
        g.stop("guide allocation");
        return;
    }
    const UINT64 id = ++nextId;
    if (FAILED(list->SetPrivateData(captureKey, sizeof id, &id))) return;
    copyGuide(list, depth, f.depth.Get());
    copyGuide(list, mv, f.motion.Get());
    f.camera = view;
    f.rw = width;
    f.rh = height;
    f.id = id;
    ++awaiting;
}

void submitted(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) {
    if (!awaiting.load(std::memory_order_acquire)) return;
    for (UINT i = 0; i < count; ++i) {
        UINT64 marker{};
        UINT size = sizeof marker;
        if (FAILED(lists[i]->GetPrivateData(captureKey, &size, &marker)) || !marker) continue;
        std::lock_guard lock(captureMutex);
        for (auto& f : generator().frames) {
            if (f.id != marker || f.owner) continue;
            f.owner = queue;
            f.order = ++nextOrder;
            --awaiting;
            break;
        }
    }
}

void present(IDXGISwapChain* chain, ID3D12CommandQueue* queue, UINT interval,
             UINT flags, Present original, bool virtualBuffers) {
    if (!active()) return;
    std::lock_guard lock(presentMutex);
    auto& g = generator();
    static const bool testVsync = [] {
        char value[2]{};
        return isolated() && GetEnvironmentVariableA("FIREFLY_FG_VSYNC", value, sizeof value) == 1 &&
               value[0] == '1';
    }();
    syncRequested = interval != 0;
    compatiblePresent = (interval == 0 && !(flags & ~UINT(DXGI_PRESENT_ALLOW_TEARING))) ||
                        (testVsync && requested() && interval == 1 && flags == 0);
    if (requested()) proxyReady = virtualBuffers;
    // Tagging/recording may overlap the previous frame's Present. Only
    // consume captures known to have reached the queue, even across toggles.
    if (!enabled()) {
        neuralVisible = false;
        std::lock_guard lockTags(tagsMutex);
        guides[0] = guides[1] = {};
        cameraViewport = UINT_MAX;
    }
    Frame* rendering;
    {
        std::lock_guard handoff(captureMutex);
        rendering = g.submittedFrame();
        if (!rendering) {
            neuralVisible = false;
            if (enabled()) {
                if (g.realCount) ++g.gaps;
                else if (nextId) {
                    static unsigned missing;
                    if (++missing == 120)
                        modLog(MOD_NAME " %s waiting for submissions outstanding=%u pendingDrops=%u busyDrops=%u",
                               label(), awaiting.load(), pendingDrops.load(), busyDrops.load());
                }
            }
            g.observe();
            g.reset = true;
            return;
        }
    }
    Frame& f = *rendering;
    if (queue == f.owner.Get() && original && !failed && enabled()) {
        UINT count = neuralMode() ? 0u : UINT(settings::get().mfg - 1);
        g.render(f, chain, queue, interval, flags, original, count, virtualBuffers);
    } else {
        static unsigned skips;
        if (enabled() && !failed && skips++ < 3)
            modLog(MOD_NAME " %s bypassed queueMatch=%d present=%d interval=%u flags=%#x proxy=%d",
                   label(), int(queue == f.owner.Get()), int(original != nullptr), interval, flags,
                   int(virtualBuffers));
        g.reset = true;
    }
    g.finish(f.owner.Get(), f);
    g.observe();
    std::lock_guard handoff(captureMutex);
    f.owner.Reset();
    f.id = 0;
}

void resize() {
    if (!active()) return;
    std::scoped_lock lock(presentMutex, captureMutex, tagsMutex);
    proxyReady = false;
    compatiblePresent = false;
    syncRequested = false;
    neuralVisible = false;
    measured = 0.f;
    guides[0] = guides[1] = {};
    cameraViewport = UINT_MAX;
    auto& g = generator();
    for (auto& f : g.frames) {
        if (!f.owner) continue;
        g.finish(f.owner.Get(), f);
        f.owner.Reset();
        f.id = 0;
    }
    if (awaiting) {
        g.stop("resize before guide submission");
        return;
    }
    g.clear();
}
}
