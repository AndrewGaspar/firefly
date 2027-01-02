#include "fg.h"
#include "fg_camera.h"
#include "stereo.h"
#include "fg_metrics.h"
#include "fg_pacer.h"
#include "fg_motion.h"
#include "motion_gpu.h"
#include "dlss.h"

#include "log.h"
#include "graphics.h"
#include "ngx.h"
#include "neural.h"
#include "settings.h"

#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string_view>
#include <type_traits>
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
        if (!neuralAllowed() || !isolated()) return 0;
        wchar_t value[2]{};
        if (GetEnvironmentVariableW(firefly ? L"FIREFLY_DLSSNR" : L"JACKSON_DLSSNR", value, 2) != 1) return 0;
        return value[0] == L'1' ? 1 : value[0] == L'2' ? 2 : 0;
    }();
    return mode;
}

int neuralMode() {
    static const int mode = [] {
        if (int labMode = testMode()) return labMode;
        return neuralAllowed() ? 2 : 0;
    }();
    return mode;
}

const char* label() { return requested() ? "DLSS-G" : "DLSS-NR"; }

int neuralPreset() {
    static int preset = [] {
        char value[2]{};
        return isolated() && GetEnvironmentVariableA("QUIVER_NEURAL_PRESET", value, 2) == 1 &&
               value[0] == '1' ? 1 : 2;
    }();
    return preset;
}

struct Tag {
    Texture resource;
    State state{};
    UINT width{}, height{}, view{};
};
struct Format {
    UINT width{}, height{}, rw{}, rh{};
    DXGI_FORMAT format{};
    bool paired{};
    bool operator==(const Format&) const = default;
    bool sameImages(Format other) const {
        other.paired = paired;
        return other == *this;
    }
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
    // Hold both source views until this submission's own fence retires,
    // even if the stereo compositor has already recycled its descriptors.
    Texture colors[2];
    Texture scene, enhanced, blended;
    neural::Timer inference;
    UINT64 measuredEpoch{};
    metrics::Patches neuralPatches;
    MotionSamples motionSamples, repairedSamples;
    motion::Slot repair;
    neural::Timer timer;
    UINT timedCount{};
    UINT64 timedPair{};
    metrics::Patches patches;
    Camera camera{};
    eyes::Frame eye{};
    UINT rw{}, rh{};
    UINT64 serial{};
    // id runs from recording until the present thread has signalled reuse.
    UINT64 id{}, order{};
    ComPtr<ID3D12CommandQueue> owner;

    // The corrected texture belongs to the current right slot. Allocation
    // alone says nothing about whether this submission actually wrote it.
    ID3D12Resource* motionInput(ID3D12Resource* corrected) const {
        if (!eye.stereo || eye.eye != 1 || !eye.pair || eye.reset || eye.retired || eye.suppress ||
            !corrected || corrected != repair.output.Get()) return motion.Get();
        return corrected;
    }

    void trimOutputs(unsigned keep) {
        for (unsigned i = keep; i < std::size(generated); ++i) generated[i].Reset();
    }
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

struct Generator {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12CommandQueue> timeline;
    Frame frames[6]; // three in-flight pairs of guide captures
    motion::Recorder repair;
    bool repairAnnounced{};
    UINT64 packedFence[3]{}, pairId{};
    unsigned nextDescriptor{};
    void* companion{};
    ngx::Params nrParams, nrCreation;
    void* nrHandles[2]{};
    Format nrFormat{}, fgFormat{};
    neural::Look previousLook{};
    bool usedNeural{}, usedGeneration{};
    UINT64 epoch{};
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
    bool reset = true, warnedUnstable{}, signalFailed{}, outputsInUse{};
    Clock::time_point last{};

    // Workers can record more than one evaluation before a queue submission.
    // Slot IDs protect unsubmitted and currently rendering work. Fences
    // protect completed CPU submissions still in use by the GPU.
    Frame* reserve() {
        Frame* oldest{};
        for (auto& f : frames)
            if (!f.id && (!oldest || f.serial < oldest->serial)) oldest = &f;
        if (!oldest) { ++pendingDrops; return nullptr; }
        if (oldest->serial) {
            const auto completed = fence->GetCompletedValue();
            if (completed == UINT64_MAX) {
                stop("device removed");
                return nullptr;
            }
            if (completed < oldest->serial) {
                ++busyDrops;
                return nullptr;
            }
        }
        oldest->colors[0].Reset();
        oldest->colors[1].Reset();
        oldest->scene.Reset();
        return oldest;
    }

    Frame* submittedFrame() {
        Frame* oldest{};
        for (auto& f : frames)
            if (f.owner && (!oldest || f.order < oldest->order)) oldest = &f;
        return oldest;
    }

    // Explicitly switching generation off can otherwise leave almost a
    // gigabyte of 4K outputs resident. Never block for outstanding work.
    void trimIdle() {
        if (!outputsInUse || !fence || signalFailed) return;
        const UINT64 done = fence->GetCompletedValue();
        if (done == UINT64_MAX) {
            stop("device removed");
            return;
        }
        outputsInUse = false;
        for (auto& f : frames) {
            if (f.id || done < f.serial) {
                outputsInUse = true;
                continue;
            }
            f.trimOutputs(0);
            f.colors[0].Reset();
            f.colors[1].Reset();
            f.scene.Reset();
        }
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
        if (format.paired != previous.paired) reset = true;
        if ((!handle && !nrHandles[0]) || format.sameImages(previous)) {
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
        if (api.create) return true;
        ngx::Api resolved{};
        if (!resolved.resolve()) return stop("NGX entry points");
        api = resolved;
        maximum = limit > 1 ? limit - 1 : 0;
        return true;
    }
    bool create(Frame& f, ID3D12CommandQueue* queue, const Format& format, bool inference) {
        auto& local = inference ? nrHandles[0] : handle;
        auto& right = inference ? nrHandles[1] : companion;
        auto& shape = inference ? nrFormat : fgFormat;
        // The features consume a single camera each. Keep the second one
        // dormant in mono so live toggles only reset history. A profile
        // launched in mono allocates its second handle on first use.
        const bool reuse = local && shape.sameImages(format);
        if (reuse && (!format.paired || right)) return true;
        if (!wait(serial)) return false;
        if (!reuse) {
            if (right) api.release(std::exchange(right, nullptr));
            if (local) api.release(std::exchange(local, nullptr));
        }
        auto& config = inference ? nrCreation : creation;
        auto& eval = inference ? nrParams : params;
        if ((!config.object && api.alloc(&config.object) != 1) ||
            (!eval.object && api.alloc(&eval.object) != 1)) return stop("parameter allocation");
        config.number("CreationNodeMask", 1);
        config.number("VisibilityNodeMask", 1);
        if (inference) {
            neural::configure(config, format.width, format.height, neuralPreset());
        } else {
            config.number("Width", format.width);
            config.number("Height", format.height);
            config.number("DLSSG.Width", format.width);
            config.number("DLSSG.Height", format.height);
            config.number("DLSSG.InternalWidth", format.rw);
            config.number("DLSSG.InternalHeight", format.rh);
            config.number("DLSSG.BackbufferFormat", format.format);
            config.number("DLSSG.MultiFrameCount", maximum);
            config.number("DLSSG.DynamicResolution", 0);
        }
        const UINT feature = inference ? neural::feature : frameGeneration;
        const auto name = inference ? "DLSS-NR" : "DLSS-G";
        UINT result = 1;
        if (!reuse) {
            result = api.create(f.list.Get(), feature, config.object, &local);
            modLog(MOD_NAME " %s create %ux%u -> %ux%u fmt=%u result=0x%x", name, format.rw, format.rh,
                   format.width, format.height, format.format, result);
        }
        if (format.paired && result == 1 && local) {
            result = api.create(f.list.Get(), feature, config.object, &right);
            modLog(MOD_NAME " %s stereo features left=%p right=%p result=%#x", name, local, right, result);
            if (local == right) right = nullptr;
        }
        if (!f.submit(queue)) return stop("creation submission");
        modLog(MOD_NAME " %s creation submitted", name);
        if (!signal(queue)) return false;
        f.serial = serial;
        if (!wait(serial) || result != 1 || !local || (format.paired && !right) || !f.next()) return stop("feature creation");
        modLog(MOD_NAME " %s creation completed", name);
        shape = format;
        reset = true;
        return true;
    }

    void inputs(Frame& f, UINT count, ID3D12Resource* color, ID3D12Resource* corrected) {
        auto& c = f.camera;
        const auto& p = params;
        p.resource("DLSSG.Backbuffer", color);
        p.resource("DLSSG.MVecs", f.motionInput(corrected));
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

    void sample(Frame& f, UINT count, List* list = nullptr, ID3D12Resource* color = nullptr) {
        if (!metrics::requested() || previous.width < 2 * metrics::Patches::width ||
            previous.height < 2 * metrics::Patches::height || (realCount % 120 != 20 && realCount != 4) ||
            !f.patches.prepare(device.Get(), previous.format, count)) return;
        if (!list) list = f.list.Get();
        if (!color) color = f.real.Get();
        for (UINT i = 0; i <= count; ++i) {
            auto* image = i ? f.generated[i - 1].Get() : color;
            auto initial = i ? write : read;
            transition(list, image, initial, source);
            f.patches.sample(list, image, i);
            transition(list, image, source, initial);
        }
    }

    // Process the two full-resolution camera images before generating
    // intermediate views. Only the complete, matched pair reaches the screen.
    bool infer(Frame& f, Frame* left, ID3D12CommandQueue* q, const neural::Look& look,
               ID3D12Resource* corrected) {
        auto* list = f.list.Get();
        const bool timed = f.inference.init(device.Get(), q);
        if (timed) {
            const double ms = f.inference.milliseconds();
            // Timings retire several frames later. A mono result must not
            // be counted as a pair after a live switch, or vice versa.
            if (f.measuredEpoch == epoch && ms >= 0) {
                totalMs += ms;
                if (++samples <= 3 || samples % 120 == 0)
                    modLog(MOD_NAME " DLSS-NR samples=%u gpuMs=%.3f meanMs=%.3f visible=%d views=%d", samples, ms,
                           totalMs / samples, int(neuralMode() == 2), left ? 2 : 1);
            }
            f.inference.start(list);
        }
        for (unsigned eye = 0; eye < (left ? 2u : 1u); ++eye) {
            auto& view = left && !eye ? *left : f;
            auto* input = left ? f.colors[eye].Get() : f.real.Get();
            auto* output = view.enhanced.Get();
            auto* composite = view.blended.Get();
            if (left) transition(list, input, dest, read);
            // A pre-HUD input also keeps glyphs and menus from affecting
            // the network's estimate of nearby shading. The compositor
            // selects this frame's native colour if the tap did not fire.
            auto* scene = stereo::neuralScene(view.eye, &view.scene) ? view.scene.Get() : input;
            neural::parameters(nrParams, previous.width, previous.height, view.rw, view.rh, scene, output,
                               view.depth.Get(), view.motionInput(corrected), view.camera.scale, view.camera.jitter,
                               view.camera.inverted == 1, reset, look);
            UINT result = api.evaluate(list, nrHandles[eye], nrParams.object, nullptr);
            static const bool trace = [] {
                char value[2]{};
                return GetEnvironmentVariableA("QUIVER_PAIR_TRACE", value, 2) == 1 && value[0] == '1';
            }();
            if (trace || reset || result != 1 || realCount % 300 == 1)
                modLog(MOD_NAME " DLSS-NR evaluation result=%#x pair=%llu eye=%u handle=%p reset=%d",
                       result, view.eye.pair, eye, nrHandles[eye], int(reset));
            if (result != 1) {
                list->Close();
                return stop("neural evaluation");
            }
            transition(list, output, write, read);
            const bool blended = stereo::blendNeural(list, input, output, composite, unsigned(&view - frames),
                                                      look.blend, look.index, view.eye);
            transition(list, output, read, write);
            if (!blended) {
                // The compositor can be one submission behind a live
                // mode switch. Finish this NGX evaluation offscreen and
                // leave the original pair intact. Neither history may
                // interpolate across the missing eye on the next frame.
                if (left) transition(list, input, read, dest);
                if (eye) transition(list, left->blended.Get(), read, write);
                if (!f.submit(q)) return stop("neural discard");
                if (++gaps % 120 == 1)
                    modLog(MOD_NAME " DLSS-NR waiting for composition pair=%llu eye=%u", view.eye.pair, eye);
                neuralVisible = false;
                reset = true;
                return false;
            }
            transition(list, composite, write, read);
            if (metrics::requested() && (realCount % 120 == 20 || reset) &&
                previous.width >= 2 * metrics::Patches::width && previous.height >= 2 * metrics::Patches::height &&
                view.neuralPatches.prepare(device.Get(), previous.format, 2)) {
                ID3D12Resource* images[] = {input, output, composite};
                for (unsigned i = 0; i < 3; ++i) {
                    const State state = i == 1 ? write : read;
                    transition(list, images[i], state, source);
                    view.neuralPatches.sample(list, images[i], i);
                    transition(list, images[i], source, state);
                }
            }
            if (left) transition(list, input, read, dest);
        }
        if (timed) {
            f.inference.stop(list);
            f.measuredEpoch = epoch;
        }
        return true;
    }

    void render(Frame& f, IDXGISwapChain* chain, ID3D12CommandQueue* q,
                UINT interval, UINT flags, Present original, UINT count, bool virtualBuffers,
                Frame* left, bool runNR, const neural::Look& look) {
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
        const Format format{UINT(d.Width), d.Height, f.rw, f.rh, d.Format, left != nullptr};
        auto& colors = f.colors;
        if (left && !stereo::pairColors(f.eye, &colors[0], &colors[1])) {
            reset = true;
            ++gaps;
            if (gaps < 8) modLog("MFG pair=%llu missing colour inputs", f.eye.pair);
            return;
        }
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
        const UINT outputs = count;
        // Both slots passed reserve's reuse fence. A lower live multiplier
        // can now give the unused full-resolution textures back to D3D12.
        outputsInUse = true;
        f.trimOutputs(outputs);
        if (left) left->trimOutputs(outputs);
        for (UINT i = 0; i < outputs; ++i) {
            if (!ensure(device.Get(), f.generated[i], format.width, format.height, d.Format, write) ||
                (left && !ensure(device.Get(), left->generated[i], format.width, format.height, d.Format, write))) {
                stop("generated allocation");
                return;
            }
        }
        if (runNR) {
            for (Frame* view : {&f, left}) {
                if (view && (!ensure(device.Get(), view->enhanced, format.width, format.height, d.Format, write) ||
                             !ensure(device.Get(), view->blended, format.width, format.height, d.Format, write))) {
                    stop("neural allocation");
                    return;
                }
            }
            if (!create(f, q, format, true)) return;
        }
        if (count && !create(f, q, format, false)) return;
        if (usedNeural != runNR || usedGeneration != bool(count) ||
            (runNR && (previousLook != look || format != previous))) {
            reset = true;
            ++epoch;
            samples = 0;
            totalMs = 0;
            if (runNR) modLog(MOD_NAME " DLSS-NR preset=%d look=%d style=%u tone=%.3f structure=%.3f skin=%.3f blend=%.3f",
                              neuralPreset(), look.index, look.style, look.tone, look.structure, look.skin, look.blend);
        }
        usedNeural = runNR;
        usedGeneration = count != 0;
        previousLook = look;
        previous = format;
        auto now = Clock::now();
        auto period = now - last;
        last = now;
        if (period > std::chrono::milliseconds(80) || f.camera.reset == 1) reset = true;
        if (left) {
            if (left->camera.reset == 1 || pairId + 1 != f.eye.pair) reset = true;
            pairId = f.eye.pair;
            if (!wait(packedFence[nextDescriptor])) return;
        }
        ++realCount;
        if (realCount == 1) modLog(MOD_NAME " %s preparing first evaluation", label());
        auto* list = f.list.Get();
        transition(list, back.Get(), display, source);
        transition(list, f.real.Get(), read, dest);
        list->CopyResource(f.real.Get(), back.Get());
        transition(list, back.Get(), source, display);
        transition(list, f.real.Get(), dest, read);

        // Both guide copies have been submitted on q. Record only on our
        // own list, once per matched pair, before either NGX feature reads.
        // The slot, heap and both input views retire on the same fence.
        ID3D12Resource* corrected{};
        if (left && !reset) {
            corrected = repair.record(device.Get(), list, f.repair,
                {left->eye, left->camera, left->depth.Get(), left->motion.Get()},
                {f.eye, f.camera, f.depth.Get(), f.motion.Get()}, f.rw, f.rh);
            if (corrected) {
                f.repairedSamples.record(list, corrected, f.eye, f.rw, f.rh);
                if (!repairAnnounced) {
                    modLog("FG motion repair recorded pair=%llu size=%ux%u nr=%d mfg=%d",
                           f.eye.pair, f.rw, f.rh, int(runNR), int(count != 0));
                    repairAnnounced = true;
                }
            }
        }
        if (runNR && !infer(f, left, q, look, corrected)) return;
        const bool showNR = runNR && neuralMode() == 2;
        const auto restoreNeural = [&] {
            if (runNR) {
                transition(list, f.blended.Get(), read, write);
                if (left) transition(list, left->blended.Get(), read, write);
            }
        };
        const auto realOutput = [&] {
            if (!showNR) return true;
            if (left) return stereo::packGenerated(list, left->blended.Get(), f.blended.Get(), back.Get(),
                                                    f.eye.swap, 15 + nextDescriptor, 0);
            copyBack(list, f.blended.Get(), read, back.Get());
            return true;
        };
        if (!count) {
            if (!realOutput()) {
                list->Close();
                stop("neural packing");
                return;
            }
            restoreNeural();
            if (!f.submit(q)) stop("inference submission");
            else neuralVisible = showNR;
            pacer.reset();
            reset = false;
            return;
        }
        pacer.configure(interval ? -1 : settings::get().mfgHz, isolated(), left ? count + 1 : 0);
        static const bool trace = [] {
            char v[2]{};
            return metrics::requested() || (GetEnvironmentVariableA("QUIVER_PAIR_TRACE", v, 2) == 1 && v[0] == '1');
        }();
        // The two cameras have different optical flow, camera motion and
        // occlusions. Only combine outputs at the same interpolation time.
        bool changed = false, interrupted = false;
        const bool timed = left && metrics::requested() && f.timer.init(device.Get(), q);
        if (timed) f.timer.start(list);
        for (unsigned eye = 0; eye < (left ? 2u : 1u); ++eye) {
            Frame& view = left && !eye ? *left : f;
            auto* color = showNR ? view.blended.Get() : left ? colors[eye].Get() : f.real.Get();
            if (left && !showNR) transition(list, color, dest, read);
            inputs(view, count, color, corrected);
            void* feature = eye ? companion : handle;
            for (UINT i = 1; i <= count; ++i) {
                params.number("DLSSG.MultiFrameIndex", i);
                params.resource("DLSSG.OutputInterpolated", view.generated[i - 1].Get());
                const UINT result = api.evaluate(list, feature, params.object, nullptr);
                if (trace || realCount == 1 || result != 1)
                    modLog("MFG evaluate pair=%llu eye=%u index=%u count=%u handle=%p reset=%u result=%#x",
                           view.eye.pair, eye, i, count, feature, unsigned(reset), result);
                if (result != 1) {
                    stop("evaluation");
                    // Never show a partial result if one eye failed.
                    list->Close();
                    return;
                }
            }
            if (left && !reset) sample(view, count, list, color);
            if (left && !showNR) transition(list, color, read, dest);
        }
        if (timed) {
            f.timer.stop(list);
            f.timedPair = f.eye.pair;
            f.timedCount = count;
        }
        if (!left && !reset) sample(f, count, list, showNR ? f.blended.Get() : f.real.Get());
        for (UINT i = 0; !reset && i < count; ++i) {
            if (left) {
                auto* l = left->generated[i].Get();
                auto* r = f.generated[i].Get();
                transition(list, l, write, read);
                transition(list, r, write, read);
                if (!stereo::packGenerated(list, l, r, back.Get(), f.eye.swap, nextDescriptor * 5 + i, i + 1)) {
                    list->Close();
                    stop("generated packing");
                    if (changed && f.next()) {
                        copyBack(f.list.Get(), f.real.Get(), read, back.Get());
                        f.submit(q);
                    }
                    return;
                }
                transition(list, l, read, write);
                transition(list, r, read, write);
            } else {
                copyBack(list, f.generated[i].Get(), write, back.Get());
            }
            if (!f.submit(q)) { stop("generated submission"); return; }
            changed = true;
            pacer.present(i == 0, false);
            LARGE_INTEGER start{};
            if (trace) QueryPerformanceCounter(&start);
            HRESULT hr = original(chain, interval, flags);
            if (trace || hr != S_OK) {
                LARGE_INTEGER time{};
                QueryPerformanceCounter(&time);
                modLog("MFG generated pair=%llu index=%u count=%u result=%#x qpc=%llu start=%llu",
                       f.eye.pair, i + 1, count, UINT(hr), UINT64(time.QuadPart), UINT64(start.QuadPart));
            }
            if (hr == S_OK) ++extraCount;
            if (!f.next() || FAILED(swap->GetBuffer(swap->GetCurrentBackBufferIndex(),
                                                       IID_PPV_ARGS(&back)))) {
                stop("buffer advance");
                return;
            }
            if (hr != S_OK) { interrupted = true; break; }
        }
        if (!realOutput()) {
            stop("neural packing");
            if (changed) copyBack(list, f.real.Get(), read, back.Get());
        } else if (changed && !showNR) copyBack(list, f.real.Get(), read, back.Get());
        restoreNeural();
        if (!f.submit(q)) stop("real submission");
        else if (changed && !interrupted) pacer.present(false, true);
        else pacer.reset();
        neuralVisible = showNR && !failed;
        if (realCount <= 3 || realCount % 300 == 0)
            modLog(MOD_NAME " DLSS-G real=%llu generated=%llu count=%u reset=%d gaps=%u pending=%u busy=%u overlap=%u",
                   realCount, extraCount, count, int(reset), gaps, pendingDrops.load(), busyDrops.load(), lockDrops.load());
        reset = interrupted;
    }

    bool signal(ID3D12CommandQueue* q) {
        if (signalFailed) return false;
        // Even a discarded capture has recorded copies. A higher value
        // signalled by a different queue must never retire those copies.
        if (timeline && timeline.Get() != q) {
            signalFailed = true;
            return stop("multiple guide queues");
        }
        if (!timeline) timeline = q;
        if (FAILED(q->Signal(fence.Get(), ++serial))) {
            signalFailed = true;
            return stop("queue signal");
        }
        return true;
    }
    void finish(ID3D12CommandQueue* q, Frame& f) {
        if (signal(q)) f.serial = serial;
    }
    void clear() {
        // No later queue signal can prove lifetime for an unsignalled
        // submission. Keep those resources until process teardown.
        if (signalFailed || !wait(serial)) return;
        if (companion) api.release(std::exchange(companion, nullptr));
        if (handle) api.release(std::exchange(handle, nullptr));
        for (auto& h : nrHandles) if (h) api.release(std::exchange(h, nullptr));
        if (nrParams.object) api.destroy(std::exchange(nrParams.object, nullptr));
        if (nrCreation.object) api.destroy(std::exchange(nrCreation.object, nullptr));
        if (params.object) api.destroy(std::exchange(params.object, nullptr));
        if (creation.object) api.destroy(std::exchange(creation.object, nullptr));
        auto native = device;
        *this = {};
        failed = false;
        device = std::move(native);
    }
};

std::mutex presentMutex, captureMutex, tagsMutex;
struct Guides {
    UINT64 number{};
    Tag depth, motion;
};
std::array<Guides, 8> guides;
Guides& guideSet(const eyes::Frame& frame) {
    const auto number = frame.number;
    auto& slot = guides[number % guides.size()];
    if (slot.number != number) slot = {number, {}, {}};
    return slot;
}
// Decide only when presenting an independent camera. Submitted captures
// can be reordered or arrive ahead of a prior held left.
enum class GuideUse { retain, discard, left, right };
GuideUse classify(const eyes::Frame& guide, const eyes::Frame& current, bool enabled) {
    if (guide.number > current.number) return GuideUse::retain;
    if (!guide.stereo || current.retired) return GuideUse::discard;
    if (!enabled || guide.pair != current.pair || guide.swap != current.swap) return GuideUse::discard;
    if (current.eye == 0 && !guide.eye && guide.number == current.number) return GuideUse::retain;
    if (current.eye == 1) {
        if (!guide.eye && guide.number + 1 == current.number) return GuideUse::left;
        if (guide.eye == 1 && guide.number == current.number) return GuideUse::right;
    }
    return GuideUse::discard;
}
// A game without render identifiers must still work in mono. When both
// identifiers exist, an older capture can never guide the current image.
enum class MonoUse { retain, discard, exact, fallback };
MonoUse classifyMono(const eyes::Frame& guide, const eyes::Frame& current) {
    if (!current.number || !guide.number)
        return guide.stereo ? MonoUse::discard : MonoUse::fallback;
    if (guide.number > current.number) return MonoUse::retain;
    if (guide.stereo || guide.number < current.number) return MonoUse::discard;
    return MonoUse::exact;
}
ViewHistory views;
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

bool neuralEnabled(const settings::Settings& options) {
    return neuralMode() && (testMode() || options.neural) && neuralSupported && options.neuralStrength() > 0 &&
           (requested() || options.mfg <= 1);
}

bool enabled() {
    if (!active() || !sdr || !compatiblePresent || failed) return false;
    auto options = settings::get();
    const bool stereo = options.enabled && options.separation > 0;
    if (!graphics::nativeFgDisabled() || dlss::gameFrameGenerationEnabled() || !dlss::stereoCompatible()) return false;
    if (stereo && !options.independent) return false;
    // During a live resize, discard the outgoing guides until SL has
    // accepted the new mode. Check the actual dimensions at capture too.
    const int custom = options.requestedMode() >= 33 ? options.requestedMode() : 0;
    if (custom != dlss::appliedScale()) return false;
    return neuralEnabled(options) || (proxyReady && options.mfg >= 2 && UINT(options.mfg) <= maxMultiplier());
}
} // namespace

bool requested() {
    static const bool enabled = [] {
        if (testMode()) return false;
#ifdef LATEST_DLSS
        if (settings::get().prepareMfg) return true;
#endif
        if (!firefly || !isolated()) return false;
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
bool sdrOutput() { return sdr; }
bool neuralRequested() {
    return neuralMode() && (testMode() || settings::get().neural) && !failed && sdr;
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

void tag(UINT type, ID3D12Resource* resource, UINT state, UINT width, UINT height, UINT viewport,
         const eyes::Frame& frame) {
    if (type > 1 || !enabled()) return;
    std::lock_guard lock(tagsMutex);
    auto& slot = guideSet(frame);
    (type ? slot.motion : slot.depth) = {resource, State(state), width, height, viewport};
}

void camera(const void* constants, UINT viewport, bool modern, const eyes::Frame& frame) {
    if (!constants || !enabled()) return;
    std::lock_guard lock(tagsMutex);
    views.record(constants, viewport, modern, frame);
}

void capture(List* list, UINT viewport, const eyes::Frame& frame) {
    if ((requested() && prepared() && !limit.load()) || (neuralMode() && !neuralSupported)) {
        static std::once_flag once;
        std::call_once(once, [] {
            ngx::Api api{};
            ngx::Params caps;
            if (!api.resolve() || api.caps(&caps.object) != 1 || !caps.object) return;
            if (neuralMode()) {
                neuralSupported = caps.available("DLSSNR.Available") == 1;
                modLog(MOD_NAME " DLSS-NR supported=%d", int(neuralSupported.load()));
            }
            if (requested()) {
                if (caps.available("FrameGeneration.Available") == 1)
                    limit = 1 + std::clamp(caps.limit("DLSSG.MultiFrameCountMax"), 1u, 5u);
                modLog(MOD_NAME " DLSS-G prepared maxMultiplier=%u", limit.load());
            }
            api.destroy(caps.object);
        });
    }
    if (!enabled()) return;
    Tag depth, mv;
    Camera view;
    {
        std::lock_guard lock(tagsMutex);
        auto& slot = guideSet(frame);
        depth = std::exchange(slot.depth, {});
        mv = std::exchange(slot.motion, {});
        if (!views.take(viewport, frame, view)) return;
    }
    // Recording must proceed while the previous frame's synthetic presents
    // are still in flight. Only the slot handoff takes the capture lock.
    std::unique_lock lock(captureMutex, std::try_to_lock);
    if (!lock) {
        // The right view can enter while Present briefly holds the ring
        // to retire the left. Give that handoff time to finish, without
        // waiting indefinitely on another renderer or a display reset.
        const auto deadline = Clock::now() + std::chrono::microseconds(150);
        do {
            SwitchToThread();
            if (lock.try_lock()) break;
        } while (Clock::now() < deadline);
        if (!lock) { ++lockDrops; return; }
    }
    auto& g = generator();
    if (failed || !list || !depth.resource || !mv.resource ||
        depth.view != viewport || mv.view != viewport ||
        list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    auto d = depth.resource->GetDesc(), m = mv.resource->GetDesc();
    UINT width = depth.width ? depth.width : UINT(d.Width);
    UINT height = depth.height ? depth.height : d.Height;
    static bool logged;
    if (!logged) {
        modLog(MOD_NAME " %s depth %ux%u fmt=%u mv %ux%u fmt=%u scale=%g,%g motion=%u reset=%u paused=%u jittered=%u dilated=%u",
               label(), width, height, d.Format, mv.width, mv.height, m.Format, view.scale[0], view.scale[1],
               view.motion, view.reset, view.paused, view.jittered, view.dilated);
        logged = true;
    }
    if (!width || !height || width > d.Width || height > d.Height || width > m.Width || height > m.Height ||
        d.SampleDesc.Count != 1 || m.SampleDesc.Count != 1 || (mv.width && mv.width != width) ||
        (mv.height && mv.height != height) || view.paused == 1 || view.ortho == 1) return;
    const int custom = settings::get().requestedMode();
    if (custom >= 33 && !dlss::matchesCustomExtent(custom, width, height)) return;
    if (frame.stereo && frame.pair % 300 == 1 && isolated()) {
        const auto m = cameraMetrics(view, frame);
        modLog("FG view frame=%llu pair=%llu eye=%u mv=%g,%g shift=%g projError=%g motionError=%g lens=%g jittered=%u dilated=%u shiftError=%g",
               frame.number, frame.pair, frame.eye, view.scale[0], view.scale[1], view.matrices[0][8],
               m.inverse, m.motion, view.matrices[2][0], view.jittered, view.dilated, m.shift);
    }
    Frame* slot = g.reserve();
    if (!slot) return;
    Frame& f = *slot;
    f.motionSamples.report();
    f.repairedSamples.report("FG repaired");
    if (f.timedCount) {
        const double ms = f.timer.milliseconds();
        if (ms >= 0) modLog("MFG timing pair=%llu count=%u gpuMs=%.3f", f.timedPair, f.timedCount, ms);
        f.timedCount = 0;
    }
    if (f.neuralPatches.count) {
        modLog("DLSS-NR sample pair=%llu eye=%u raw,composited", f.eye.pair, f.eye.eye);
        f.neuralPatches.report();
    }
    if (f.patches.count && f.eye.stereo)
        modLog("MFG sample pair=%llu eye=%u", f.eye.pair, f.eye.eye);
    f.patches.report();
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
    f.motionSamples.record(list, f.motion.Get(), frame, width, height);
    f.camera = view;
    f.eye = frame;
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

unsigned present(IDXGISwapChain* chain, ID3D12CommandQueue* queue, UINT interval,
                 UINT flags, Present original, bool virtualBuffers, const eyes::Frame& frame, bool completed) {
    if (!active()) return 0;
    std::lock_guard lock(presentMutex);
    auto& g = generator();
    const auto before = g.extraCount;
    static const bool testVsync = [] {
        char value[2]{};
        return isolated() && GetEnvironmentVariableA("FIREFLY_FG_VSYNC", value, sizeof value) == 1 &&
               value[0] == '1';
    }();
    syncRequested = interval != 0;
    compatiblePresent = (interval == 0 && !(flags & ~UINT(DXGI_PRESENT_ALLOW_TEARING))) ||
                        (((testVsync && requested()) || (neuralMode() && !requested())) && interval == 1 && flags == 0);
    if (requested()) proxyReady = virtualBuffers;
    // Tagging/recording may overlap the previous frame's Present. Only
    // consume captures known to have reached the queue, even across toggles.
    if (!enabled()) {
        neuralVisible = false;
        std::lock_guard lockTags(tagsMutex);
        guides = {};
        views.clear();
    }
    // A held left stays in the ring until its right reaches the same
    // direct queue. Match by render ID rather than whichever list the
    // worker happened to submit first. Retire stale, never future, eyes.
    const bool ready = enabled();
    const auto options = settings::get();
    const bool wantPair = options.enabled && options.independent && options.separation > 0;
    Frame *rendering{}, *left{};
    Frame* retired[std::extent_v<decltype(g.frames)>]{};
    unsigned n{};
    {
        std::lock_guard handoff(captureMutex);
        if (frame.stereo) {
            for (auto& f : g.frames) {
                if (!f.owner) continue;
                switch (classify(f.eye, frame, ready)) {
                case GuideUse::retain: continue;
                case GuideUse::discard: break;
                case GuideUse::left: left = &f; break;
                case GuideUse::right: rendering = &f; break;
                }
                retired[n++] = &f;
            }
        } else if (frame.number && !wantPair) {
            Frame* fallback{};
            for (auto& f : g.frames) {
                if (!f.owner) continue;
                switch (classifyMono(f.eye, frame)) {
                case MonoUse::retain: continue;
                case MonoUse::discard: break;
                case MonoUse::exact: rendering = &f; break;
                case MonoUse::fallback:
                    if (!fallback || f.order < fallback->order) fallback = &f;
                    continue;
                }
                retired[n++] = &f;
            }
            if (fallback) {
                retired[n++] = fallback;
                if (!rendering) rendering = fallback;
            }
        } else {
            rendering = g.submittedFrame();
            if (rendering && !rendering->eye.stereo) retired[n++] = rendering;
            else if (rendering && (!wantPair || rendering->eye.number <= frame.number)) {
                retired[n++] = rendering;
                rendering = nullptr;
            } else rendering = nullptr;
        }
    }
    bool attempted{};
    if (!frame.stereo || frame.eye) {
        const bool match = !frame.stereo || (completed && left && rendering &&
            sameHead(left->eye, frame) && sameHead(rendering->eye, frame) &&
            left->owner.Get() == queue && left->rw == rendering->rw && left->rh == rendering->rh);
        if (ready && frame.stereo == wantPair && rendering && rendering->owner.Get() == queue && match && original) {
            const auto m = options.mfg;
            const UINT count = proxyReady && m >= 2 && UINT(m) <= maxMultiplier() ? UINT(m - 1) : 0;
            const bool runNR = neuralEnabled(options);
            if ((runNR || count) && (!frame.stereo || virtualBuffers)) {
                attempted = true;
                g.render(*rendering, chain, queue, interval, flags, original, count, virtualBuffers, left,
                         runNR, neural::look(options));
            }
        }
        if (!attempted) {
            neuralVisible = false;
            if (ready && ++g.gaps % 120 == 1)
                modLog(MOD_NAME " %s gap pair=%llu left=%d current=%d submitted=%u complete=%d "
                       "present=%d outstanding=%u pending=%u busy=%u overlap=%u", label(), frame.pair,
                       int(left != nullptr), int(rendering != nullptr), n, int(completed), int(original != nullptr),
                       awaiting.load(), pendingDrops.load(), busyDrops.load(), lockDrops.load());
            g.reset = true;
        }
        if (!frame.stereo || completed) g.observe();
    }
    for (unsigned i = 0; i < n; ++i) g.finish(retired[i]->owner.Get(), *retired[i]);
    if (attempted && left) {
        g.packedFence[g.nextDescriptor] = rendering->serial;
        g.nextDescriptor = (g.nextDescriptor + 1) % std::size(g.packedFence);
    }
    std::lock_guard handoff(captureMutex);
    for (unsigned i = 0; i < n; ++i) {
        retired[i]->owner.Reset();
        retired[i]->id = 0;
    }
    if (requested() && options.mfg <= 1) g.trimIdle();
    return unsigned(g.extraCount - before);
}

void resize() {
    if (!active()) return;
    std::scoped_lock lock(presentMutex, captureMutex, tagsMutex);
    proxyReady = false;
    compatiblePresent = false;
    syncRequested = false;
    neuralVisible = false;
    measured = 0.f;
    guides = {};
    views.clear();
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
