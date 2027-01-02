// Both games call Streamline from the executable. Part I resolves the 1.x API
// dynamically, Part II imports the 2.x API. Leave the signed NVIDIA DLLs alone.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>

#include "hooks.h"
#include "aim.h"
#include "comfort.h"
#include "audio.h"
#include "graphics.h"
#include "dlss.h"
#include "dlss_motion_gpu.h"
#include "fg.h"
#include "fg_camera.h"
#include "fg_delivery.h"
#include "presentation_meter.h"
#include "flip.h"
#include "flip_policy.h"
#include "sync_policy.h"
#include "log.h"
#include "settings.h"
#include "display.h"
#include "stereo.h"
#include "eyes.h"
#ifdef QUIVER_DEPTH_PROBE
#include "../research/depth/probe.h"
#endif

namespace fg {
static PresentationMeter meter;
PresentationCounts presentationCounts() { return meter.snapshot(); }
}

namespace hooks {
namespace {
using Microsoft::WRL::ComPtr;
constexpr bool firefly = std::string_view(MOD_ID) == "firefly";

// x64 prefixes of the public Streamline structures (sl.h, sl_consts.h,
// sl_core_types.h and sl_struct.h). SL 2 adds a header to each structure.
// Only ResourceTag is traversed as an array, so its full stride matters.
struct Header {
    const Header* next;
    GUID type;
    size_t version;
};
struct Extent { UINT top, left, width, height; };
struct Resource {
    char type;
    ID3D12Resource* native;
    void* memory;
    void* view;
    UINT state;
};
struct Camera {
    float transforms[5][16], jitter[2], mvScale[2], pinhole[2], basis[4][3];
    float nearZ, farZ, fov, aspect, invalidMotion;
    // SL 2 omits the paused flag that follows reset in SL 1.
    unsigned char inverted, motion, motion3D, reset, flags[4];
};
struct Resource2 { Header header; Resource value; };
// Include the tail fields when forwarding camera constants through a local copy.
struct Constants1 { Camera value; const void* extension; };
struct Constants2 { Header header; Camera value; float minRelativeLinearDepth; };
struct Viewport { Header header; UINT id; };
struct Tag {
    Header header;
    const Resource2* resource;
    UINT type, lifetime;
    Extent extent;
};
static_assert(sizeof(Header) == 32 && sizeof(Tag) == 64);
static_assert(offsetof(Resource, native) == 8 && offsetof(Resource, state) == 32);
static_assert(offsetof(Camera, nearZ) == 392 && offsetof(Camera, inverted) == 412 && sizeof(Camera) == 420);
static_assert(offsetof(Camera, reset) == 415 && sizeof(Constants1) == 432 && sizeof(Constants2) == 456);

constexpr UINT dlssFeature = 0, depthTag = 0;
constexpr GUID tagType{0x4c6a5aad,0xb445,0x496c,{0x87,0xff,0x1a,0xf3,0x84,0x5b,0xe6,0x53}};
constexpr GUID viewType{0x171b6435,0x9b3c,0x4fc8,{0x99,0x94,0xfb,0xe5,0x25,0x69,0xaa,0xa4}};
constexpr GUID queueKey{0x6ac1eb0a,0x99e4,0x41c0,{0x88,0xc1,0x59,0x26,0x28,0x2e,0xaf,0x9d}};
constexpr GUID windowKey{0x626624de,0x6238,0x45a4,{0x81,0xf6,0xab,0x92,0xb2,0x8d,0x43,0x3a}};
constexpr GUID evalKey{0x0625adb2,0x4511,0x4b45,{0x9d,0x84,0x69,0x34,0x82,0x12,0xb2,0x2f}};

struct Depth {
    ID3D12Resource* texture{};
    UINT state{};
    Extent extent{};
    UINT viewport{};
};
struct Projection {
    float nearZ{}, farZ{};
    bool inverted{};
    UINT viewport{};
    int sign{};
    eyes::Frame camera{};
    uintptr_t token{};
};

// These games use a single scene viewport. Refuse mismatches if another
// viewport interrupts it. Never reuse a tag after its evaluation or a resize.
std::mutex frameLock;
Depth pending;
Projection projection;
Projection history[16];
unsigned nextCamera{};
std::atomic<ID3D12CommandList*> firstList;
bool labRun() {
    static const bool lab = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) != 0;
    return lab;
}

bool pairTrace() {
    static const bool trace = [] {
        wchar_t value[2]{};
        return labRun() && GetEnvironmentVariableW(L"QUIVER_PAIR_TRACE", value, 2) == 1 &&
               value[0] == L'1';
    }();
    return trace;
}

void traceTag(UINT type, const Resource* resource, Extent extent, UINT viewport, int lifetime, const char* site) {
    if (type >= 128 || !resource || resource->type || !resource->native) return;
    static std::atomic_bool logged[128];
    if (logged[type].load(std::memory_order_relaxed) || logged[type].exchange(true)) return;
    auto d = resource->native->GetDesc();
    modLog("SL %s tag=%u viewport=%u lifetime=%d resource=%p format=%u state=%#x texture=%llux%u extent=%ux%u",
           site, type, viewport, lifetime, resource->native, d.Format, resource->state,
           d.Width, d.Height, extent.width, extent.height);
}

void setCamera(const Camera* camera, UINT viewport, const eyes::Frame& frame, uintptr_t token) {
    if (!camera) return;
    std::lock_guard guard(frameLock);
    if (frame.stereo && !viewport && pairTrace()) {
        modLog("SL eye frame=%llu pair=%llu eye=%u position=%g,%g,%g proj=%g,%g jitter=%g,%g reset=%u "
               "headX=%g headY=%g headScale=%g p00=%g p11=%g fov=%g previousHeadScale=%g",
               frame.number, frame.pair, frame.eye, camera->basis[0][0], camera->basis[0][1],
               camera->basis[0][2], camera->transforms[0][8], camera->transforms[0][9],
               camera->jitter[0], camera->jitter[1], unsigned(camera->reset),
               frame.headX, frame.headY, frame.headScale, camera->transforms[0][0],
               camera->transforms[0][5], camera->fov, frame.previousHeadScale);
    }
    static bool logged;
    if (!logged) {
        modLog("SL camera viewport=%u near=%g far=%g inverted=%u fov=%g aspect=%g projection[10,11,14]=%g,%g,%g",
               viewport, camera->nearZ, camera->farZ, camera->inverted, camera->fov,
               camera->aspect, camera->transforms[0][10], camera->transforms[0][11],
               camera->transforms[0][14]);
        logged = true;
    }
    // Both optical centres can lie on the same side of screen centre.
    // The eye marker measures projection relative to the common frustum.
    const float shift = camera->transforms[0][8] - frame.headX;
    projection = {camera->nearZ, camera->farZ, camera->inverted == 1, viewport,
                  int(shift > 0) - int(shift < 0), frame, token};
    history[nextCamera++ % std::size(history)] = projection;
}

// SL can evaluate an earlier camera after the next engine frame starts.
// Preserve the same immutable eye identity for constants, NGX and GPU tags.
Projection evaluated(uintptr_t token, UINT viewport) {
    std::lock_guard guard(frameLock);
    for (unsigned i = 0; i < std::size(history) && i < nextCamera; ++i) {
        const auto& p = history[(nextCamera - i - 1) % std::size(history)];
        if (p.token == token && p.viewport == viewport) return p;
    }
    // Never adopt a newer eye when the requested camera token is absent.
    // The invalid viewport also suppresses depth capture and guide use.
    Projection missing{};
    missing.viewport = UINT_MAX;
    return missing;
}

Depth depthOf(const Resource* r, Extent e, UINT viewport) {
    if (!r || r->type || !r->native || r->state == UINT_MAX || e.left || e.top) return {};
    return {r->native, r->state, e, viewport};
}

void setDepth(Depth d) {
    // Hold a reference only while waiting for evaluate. A cancelled or
    // skipped evaluation is discarded at the next tag or ResizeBuffers.
    // Recording can overlap the previous Present, so do not discard it there.
    if (d.texture) d.texture->AddRef();
    Depth old;
    {
        std::lock_guard guard(frameLock);
        old = std::exchange(pending, d);
    }
    if (old.texture) old.texture->Release();
}

bool wantsStereo(const settings::Settings& s) {
    return s.enabled && s.separation > 0 && !graphics::fsrFrameGeneration() && dlss::stereoCompatible();
}

// The caller owns this complete ABI copy through the original SL call.
// Guide consumers take their own snapshots before the stack frame ends.
template<class T>
const T* cameraOverrides(const T* camera, T& local, const eyes::Frame& eye) {
    const bool reset = dlss::resetHistory(camera->value.reset == 1, eye);
    const auto fov = fg::trackedFov(camera->value.fov, camera->value.transforms[0], eye);
    if (!reset && !fov) return camera;
    local = *camera;
    if (reset) local.value.reset = 1;
    if (fov) local.value.fov = *fov;
    return &local;
}

void capture(ID3D12GraphicsCommandList* list, UINT viewport, const Depth* local,
             const Projection* evaluation) {
    Depth d;
    Projection p;
    ComPtr<ID3D12Resource> keepAlive;
    {
        std::lock_guard guard(frameLock);
        d = local ? *local : pending;
        keepAlive.Attach(pending.texture);
        pending = {};
        p = evaluation ? *evaluation : projection;
    }
    static std::atomic<unsigned> probes;
    if (probes.fetch_add(1, std::memory_order_relaxed) < 3) {
        modLog("SL eval viewport=%u list=%p type=%d depth=%p state=%#x extent=%ux%u viewport=%u",
               viewport, list, list ? int(list->GetType()) : -1, d.texture, d.state,
               d.extent.width, d.extent.height, d.viewport);
        if (list && labRun()) {
            list->SetPrivateData(evalKey, sizeof(list), &list);
            firstList.store(list);
        }
    }
    const bool extent = d.texture && d.viewport == viewport && d.extent.width && d.extent.height;
    // The underlying allocation can be larger than the rendered area.
    // Compare per-eye tagged extents only for a matched evaluation token.
    if (extent && evaluation && !viewport && p.viewport == viewport && p.camera.stereo)
        eyes::inputExtent(p.camera, d.extent.width, d.extent.height);
    if (extent && labRun()) {
        static std::atomic<UINT64> lastDepth;
        const UINT64 size = UINT64(d.extent.width) << 32 | d.extent.height;
        if (lastDepth.exchange(size, std::memory_order_relaxed) != size)
            modLog("DLSS evaluated depth=%ux%u mode=%d scale=%d", d.extent.width, d.extent.height,
                   dlss::appliedMode(), dlss::appliedScale());
    }
    const auto options = settings::get();
    if (options.independent && evaluation && pairTrace() && viewport == 0)
        stereo::tag(list, p.camera, p.sign);
    // A live switch to depth may arrive after the engine queued an offset
    // camera. Wait for a mono projection before applying depth separation.
    if (options.independent || p.camera.stereo || !list || !d.texture ||
        d.viewport != viewport || p.viewport != viewport || !wantsStereo(options)) return;
    stereo::capture(list, d.texture, D3D12_RESOURCE_STATES(d.state),
                    d.extent.width, d.extent.height, p.inverted, p.nearZ, p.farZ);
}

// SL 1.4.7
bool (*originalTag1)(const Resource*, UINT, UINT, const Extent*);
bool (*originalCamera1)(const Constants1*, UINT, UINT);
bool (*originalEval1)(ID3D12GraphicsCommandList*, UINT, UINT, UINT);

bool tag1(const Resource* resource, UINT type, UINT viewport, const Extent* extent) {
    traceTag(type, resource, extent ? *extent : Extent{}, viewport, -1, "legacy");
    const bool ok = originalTag1(resource, type, viewport, extent);
    if (type <= 1) {
        auto d = ok ? depthOf(resource, extent ? *extent : Extent{}, viewport) : Depth{};
        if (type == depthTag) setDepth(d);
        const auto eye = eyes::render();
        fg::tag(type, d.texture, d.state, d.extent.width, d.extent.height, viewport, eye);
        dlss::motion::tag(type, d.texture, d.state, d.extent.width, d.extent.height, viewport, eye);
    }
    return ok;
}
bool camera1(const Constants1* camera, UINT frame, UINT viewport) {
    const auto eye = eyes::render();
    if (pairTrace()) modLog("SL legacy camera token=%u render=%llu", frame, eye.number);
    Constants1 local;
    if (camera && !viewport) camera = cameraOverrides(camera, local, eye);
    if (camera) {
        setCamera(&camera->value, viewport, eye, frame);
        fg::camera(&camera->value, viewport, false, eye);
        dlss::motion::camera(&camera->value, viewport, false, eye);
    }
    return originalCamera1(camera, frame, viewport);
}
bool eval1(ID3D12GraphicsCommandList* list, UINT feature, UINT frame, UINT viewport) {
    if (feature == dlssFeature) {
        const auto p = evaluated(frame, viewport);
        if (pairTrace()) modLog("SL legacy eval token=%u render=%llu", frame, p.camera.number);
        dlss::beforeEvaluate(p.camera);
        capture(list, viewport, nullptr, &p);
        if (p.viewport == viewport) {
            fg::capture(list, viewport, p.camera);
            dlss::motion::Scope scope(dlss::motion::capture(list, viewport, p.camera));
            return originalEval1(list, feature, frame, viewport);
        }
    }
    return originalEval1(list, feature, frame, viewport);
}

// SL 2.7.2. A tag supplied directly to evaluate has priority over a global tag.
// eOnlyValidNow (0) has no usable lifetime beyond slSetTag itself.
int (*originalTag2)(const Viewport*, const Tag*, UINT, ID3D12GraphicsCommandList*);
int (*originalCamera2)(const Constants2*, const void*, const Viewport*);
int (*originalEval2)(UINT, const void*, const Header**, UINT, ID3D12GraphicsCommandList*);

Depth depthOf(const Tag& tag, UINT viewport) {
    return depthOf(tag.resource ? &tag.resource->value : nullptr, tag.extent, viewport);
}

int tag2(const Viewport* view, const Tag* tags, UINT count, ID3D12GraphicsCommandList* list) {
    if (view && tags) {
        for (UINT i = 0; i < count; ++i) {
            const auto& t = tags[i];
            if (t.header.type != tagType) continue;
            if (t.resource) traceTag(t.type, &t.resource->value, t.extent, view->id, t.lifetime, "global");
            if (t.type != depthTag) continue;
            Depth d = depthOf(t, view->id);
            if (t.lifetime == 0) capture(list, view->id, &d, nullptr);
            else setDepth(d);
        }
    }
    int result = originalTag2(view, tags, count, list);
    if (result != 0) setDepth({});
    return result;
}
int camera2(const Constants2* camera, const void* frame, const Viewport* view) {
    const auto eye = eyes::render();
    Constants2 local;
    if (camera && view && !view->id) camera = cameraOverrides(camera, local, eye);
    if (camera && view) {
        setCamera(&camera->value, view->id, eye, reinterpret_cast<uintptr_t>(frame));
        fg::camera(&camera->value, view->id, true, eye);
        dlss::motion::camera(&camera->value, view->id, true, eye);
    }
    return originalCamera2(camera, frame, view);
}
int eval2(UINT feature, const void* frame, const Header** inputs, UINT count,
          ID3D12GraphicsCommandList* list) {
    if (feature == dlssFeature) {
        const Tag* local = nullptr;
        const Tag* motion = nullptr;
        UINT viewport = 0;
        for (UINT i = 0; inputs && i < count; ++i) {
            const Header* h = inputs[i];
            if (!h) continue;
            if (h->type == viewType) viewport = reinterpret_cast<const Viewport*>(h)->id;
            if (h->type == tagType) {
                auto* tag = reinterpret_cast<const Tag*>(h);
                if (tag->resource) traceTag(tag->type, &tag->resource->value, tag->extent,
                                            viewport, tag->lifetime, "local");
                if (tag->type == depthTag) local = tag;
                if (tag->type == 1) motion = tag;
            }
        }
        Depth d = local ? depthOf(*local, viewport) : Depth{};
        const auto p = evaluated(reinterpret_cast<uintptr_t>(frame), viewport);
        dlss::beforeEvaluate(p.camera);
        capture(list, viewport, local ? &d : nullptr, &p);
        // Both tags must be supplied on this evaluation. Do not mix in
        // earlier global resources or guides from another viewport.
        if (local && motion && p.viewport == viewport) {
            auto mv = depthOf(*motion, viewport);
            fg::tag(0, d.texture, d.state, d.extent.width, d.extent.height, viewport, p.camera);
            fg::tag(1, mv.texture, mv.state, mv.extent.width, mv.extent.height, viewport, p.camera);
            fg::capture(list, viewport, p.camera);
            dlss::motion::tag(0, d.texture, d.state, d.extent.width, d.extent.height, viewport, p.camera);
            dlss::motion::tag(1, mv.texture, mv.state, mv.extent.width, mv.extent.height, viewport, p.camera);
            dlss::motion::Scope scope(dlss::motion::capture(list, viewport, p.camera));
            return originalEval2(feature, frame, inputs, count, list);
        }
    }
    return originalEval2(feature, frame, inputs, count, list);
}

template<class T>
void* redirect(void* fn, T& original, T replacement) {
    original = reinterpret_cast<T>(fn);
    return reinterpret_cast<void*>(replacement);
}

void* wrap(const char* name, void* fn, bool legacy) {
    if (!std::strcmp(name, "slSetTag"))
        return legacy ? redirect(fn, originalTag1, tag1) : redirect(fn, originalTag2, tag2);
    if (!std::strcmp(name, "slSetConstants"))
        return legacy ? redirect(fn, originalCamera1, camera1) : redirect(fn, originalCamera2, camera2);
    if (!std::strcmp(name, "slEvaluateFeature"))
        return legacy ? redirect(fn, originalEval1, eval1) : redirect(fn, originalEval2, eval2);
    return dlss::wrap(name, fn, legacy);
}

decltype(&GetProcAddress) originalLookup;
FARPROC WINAPI lookup(HMODULE module, const char* name) {
    FARPROC fn = originalLookup(module, name);
    if (!fn || IS_INTRESOURCE(name) || std::strncmp(name, "sl", 2) ||
        module != GetModuleHandleW(L"sl.interposer.dll")) return fn;
    return reinterpret_cast<FARPROC>(wrap(name, reinterpret_cast<void*>(fn), true));
}

// One pointer exchange per slot, with the original page protection restored.
bool replace(void** slot, void* value) {
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

unsigned imported;
std::mutex tableLock;

// Only patch the first implementation of each DXGI method. A wrapper around
// the native implementation must not replace the original with our own hook.
template<class T>
void patch(IUnknown* object, size_t index, T& original, T replacement) {
    std::lock_guard guard(tableLock);
    if (original) return;
    void** slot = *reinterpret_cast<void***>(object) + index;
    original = reinterpret_cast<T>(*slot);
    if (!replace(slot, reinterpret_cast<void*>(replacement))) {
        original = nullptr;
        modLog("Failed to patch vtable slot %zu", index);
    }
}

void (STDMETHODCALLTYPE *originalExecute)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
void STDMETHODCALLTYPE execute(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) {
#ifdef QUIVER_DEPTH_PROBE
    depth_probe::submitted(queue, count, lists);
#endif
    // Confirm evaluation and presentation use the same queue in lab logs.
    if (auto* target = firstList.load(std::memory_order_relaxed)) {
        static std::atomic<unsigned> batches;
        unsigned batch = batches.fetch_add(1);
        if (batch >= 256) firstList.store(nullptr);
        for (UINT i = 0; i < count; ++i) {
            ID3D12CommandList* marker = nullptr;
            UINT size = sizeof(marker);
            lists[i]->GetPrivateData(evalKey, &size, &marker);
            if (lists[i] == target || marker == target) {
                modLog("SL eval list %p submitted as %p on queue %p", target, lists[i], queue);
                firstList.store(nullptr);
                break;
            }
        }
    }
    originalExecute(queue, count, lists);
    fg::submitted(queue, count, lists);
    dlss::motion::submitted(queue, count, lists);
}

ComPtr<ID3D12CommandQueue> presentingQueue(IDXGISwapChain* chain) {
    ComPtr<ID3D12CommandQueue> queue;
    UINT size = sizeof(void*);
    chain->GetPrivateData(queueKey, &size, queue.GetAddressOf());
    return queue;
}

// Only the game's queries see virtual buffers. Composition and generated
// frames always use the physical image DXGI will actually display.
thread_local bool inPresent;
UINT (STDMETHODCALLTYPE *originalIndex)(IDXGISwapChain3*);
UINT STDMETHODCALLTYPE currentIndex(IDXGISwapChain3* chain) {
    const UINT real = originalIndex(chain);
    return inPresent ? real : flip::index(chain, real);
}

HRESULT (STDMETHODCALLTYPE *originalBuffer)(IDXGISwapChain*, UINT, REFIID, void**);
HRESULT STDMETHODCALLTYPE getBuffer(IDXGISwapChain* chain, UINT i, REFIID iid, void** out) {
    auto hr = originalBuffer(chain, i, iid, out);
    if (!inPresent && SUCCEEDED(hr)) {
        inPresent = true;
        flip::buffer(chain, i, iid, out, hr);
        inPresent = false;
    }
    return hr;
}

struct Display {
    bool held{};
    UINT64 pair{};
    LARGE_INTEGER start{};
    bool mfg{}, neural{};
    fg::PresentationGroup group{};
};

bool launchSyncOff() {
    static const bool off = [] {
        char dxvk[4096]{}, vkd3d[64]{};
        auto n = GetEnvironmentVariableA("DXVK_CONFIG", dxvk, sizeof dxvk);
        auto m = GetEnvironmentVariableA("VKD3D_SWAPCHAIN_PRESENT_MODE", vkd3d, sizeof vkd3d);
        return n < sizeof dxvk && m < sizeof vkd3d && flip::syncOff({dxvk, n}, {vkd3d, m});
    }();
    return off;
}

void tracePresent(const Display& display, HRESULT hr) {
    if (!display.pair) return;
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    static const auto frequency = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    auto report = [&](const char* phase) {
        modLog("%s real pair=%llu result=%#x qpc=%llu frequency=%llu start=%llu",
               phase, display.pair, unsigned(hr), UINT64(now.QuadPart), UINT64(frequency),
               UINT64(display.start.QuadPart));
    };
    if (display.mfg) report("MFG");
    if (display.neural) report("NR");
}

// Overlap only the final pacing delay with the game's *next* virtual
// render. The packed real image is already on the physical back buffer,
// and the render, FG, restore and fence submissions have all returned.
// Don't let the next logical Present touch physical images until this
// flip retires. This keeps the worker independent of all renderer locks,
// command lists, interpolation descriptors and image lifetimes.
std::atomic<IDXGISwapChain*> delivering{};
struct RealFlip {
    std::mutex lock;
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ComPtr<IDXGISwapChain> chain;
    fg::delivery::Clock::time_point due;
    Display display;
    fg::Present original{};
    UINT flags{};
    HRESULT status{};

    static DWORD WINAPI run(void* context) {
        auto& work = *static_cast<RealFlip*>(context);
        inPresent = true;
        fg::delivery::started = fg::delivery::wait(work.due);
        if (work.display.pair) QueryPerformanceCounter(&work.display.start);
        work.status = work.original(work.chain.Get(), 0, work.flags);
        tracePresent(work.display, work.status);
        if (work.status != S_OK) modLog("Deferred real Present returned %#x", UINT(work.status));
        work.chain.Reset();
        inPresent = false;
        SetEvent(work.done);
        return 0;
    }

    bool post(IDXGISwapChain* sc, UINT f, fg::Present fn, const Display& d,
              fg::delivery::Clock::time_point deadline) {
        std::lock_guard guard(lock);
        if (delivering.load() || !done || !ResetEvent(done)) return false;
        chain = sc;
        due = deadline;
        original = fn;
        display = d;
        flags = f;
        delivering.store(sc);
        if (QueueUserWorkItem(run, this, WT_EXECUTEDEFAULT)) return true;
        delivering.store(nullptr);
        chain.Reset();
        return false;
    }

    HRESULT flush(IDXGISwapChain* sc) {
        std::lock_guard guard(lock);
        if (delivering.load() != sc) return S_OK;
        // On timeout keep the outstanding job and its chain protected.
        // No buffer access, resize or color change can pass this barrier
        // until the callback itself confirms retirement.
        DWORD result = WaitForSingleObject(done, 500);
        if (result != WAIT_OBJECT_0) {
            fg::delivery::unavailable = true;
            modLog("Deferred real Present wait failed (%#x)", unsigned(result));
            return DXGI_ERROR_WAS_STILL_DRAWING;
        }
        delivering.store(nullptr);
        fg::meter.finish(display.group, status == S_OK);
        if (status != S_OK) fg::delivery::unavailable = true;
        return status;
    }
};

RealFlip& worker() {
    // The process owns the proxy. Avoid COM and worker teardown in DllMain.
    static auto* work = new RealFlip;
    return *work;
}

HRESULT flush(IDXGISwapChain* sc) {
    if (inPresent || delivering.load() != sc) return S_OK;
    return worker().flush(sc);
}

Display beforePresent(IDXGISwapChain* chain, UINT& interval, UINT flags, fg::Present real) {
    if (flags & DXGI_PRESENT_TEST) return {};
    static std::atomic<bool> entered;
    const bool first = !entered.load(std::memory_order_relaxed) && !entered.exchange(true);
    if (first) modLog("First present on %p, interval=%u flags=%#x", chain, interval, flags);
    auto queue = presentingQueue(chain);
    if (!queue) return {};
    HWND hwnd{};
    UINT size = sizeof(hwnd);
    if (SUCCEEDED(chain->GetPrivateData(windowKey, &size, &hwnd))) display::window(hwnd);
    settings::poll();
    dlss::beforePresent();
    auto s = settings::get();
    aim::poll(s);
    const bool expectsProxy = flip::requested();
    const bool virtualized = expectsProxy && flip::blit(chain, queue.Get());
    if (s.prepareMfg) {
        const flip::SyncPolicy sync{launchSyncOff(), fg::requested(), virtualized, real != nullptr,
            fg::sdrOutput(), graphics::nativeFgDisabled() && !dlss::gameFrameGenerationEnabled() &&
                             dlss::stereoCompatible()};
        const bool overrideSync = sync.overrideInterval(interval, flags);
        settings::reportSyncOverride(overrideSync);
        // Use the same interval for generated and real Present/Present1
        // calls. The game retains its own setting and its original flags.
        if (overrideSync) interval = 0;
    }
    const bool packed = wantsStereo(s);
    if (!packed || !s.independent) dlss::motion::resize();
    const auto frame = eyes::present();
    // Advance the game's logical buffer even for a held left
    // eye. Never skip a flip while the game renders to physical buffers.
    const bool mayHold = virtualized && real && !(flags & ~DXGI_PRESENT_ALLOW_TEARING);
    const auto result = stereo::present(chain, queue.Get(), packed ? s.separation : 0.0f,
                                         s.convergence, s.swapEyes,
                                         packed && s.independent ? &frame : nullptr, mayHold);
    if (s.enabled && s.independent && s.separation > 0) {
        const char* issue = nullptr;
        if (!packed) issue = "Disable frame generation";
        else if (!result.packed) issue = "Stereo compositor unavailable";
        else if (!result.paired) {
            issue = eyes::issue();
            if (!issue) issue = "Waiting for matching eyes";
        }
        settings::reportPair(frame, result.packed, issue);
    } else settings::report(result.packed);
    // Always retire submitted guides. Only a fresh, packed right eye may
    // generate a stereo output. A repeated pair never advances FG history.
    // Standalone mono inference can process a physical back buffer when
    // the optional logical chain was never allocated. A partial virtual
    // chain, camera pair or any direct MFG path still requires a good blit.
    const bool requiresProxy = fg::requested() || flip::active(chain);
    const flip::Policy policy{requiresProxy, virtualized, s.enabled && s.separation > 0,
                              packed && s.independent};
    const bool completed = policy.completed(frame, result.packed && result.paired, result.held);
    const bool generate = policy.allowGeneration(frame, completed);
    const unsigned generated = fg::present(chain, queue.Get(), interval, flags,
                                            generate ? real : nullptr, virtualized, frame, completed);
    Display display{result.held};
    const auto mode = policy.camerasActive ? fg::ViewMode::cameras :
                      packed ? fg::ViewMode::depth : fg::ViewMode::mono;
    const bool native = graphics::fsrFrameGeneration() || dlss::gameFrameGenerationEnabled();
    if (!result.held)
        display.group = {chain, mode, !native && fg::requested() && fg::prepared(), native,
                         completed ? frame.pair : 0, generated};
    if (completed && virtualized && pairTrace()) {
        display.mfg = s.mfg >= 2;
        display.neural = fg::neuralActive();
        if (display.mfg || display.neural) display.pair = frame.pair;
    }
    if (auto due = std::exchange(fg::delivery::deferred, {}); due != fg::delivery::Clock::time_point{}) {
        if (completed && mayHold && !interval && worker().post(chain, flags, real, display, due)) {
            static std::atomic<bool> firstDeferred{true};
            if (firstDeferred.exchange(false)) modLog("MFG overlapping final real flip");
            return {true};
        }
        fg::delivery::unavailable = true;
        modLog("Could not defer real flip, continuing synchronously");
        fg::delivery::started = fg::delivery::wait(due);
    }
    if (display.pair) QueryPerformanceCounter(&display.start);
    return display;
}

void afterPresent(IDXGISwapChain* chain, UINT flags, const Display& display, HRESULT hr) {
    if (flags & DXGI_PRESENT_TEST) return;
    tracePresent(display, hr);
    fg::meter.finish(display.group, hr == S_OK);
    if (flip::requested()) flip::advance(chain, hr);
}

void beforeResize(IDXGISwapChain* chain) {
    if (!presentingQueue(chain)) return;
    fg::meter.resize(chain);
    setDepth({});
    eyes::reset();
    {
        std::lock_guard guard(frameLock);
        projection = {};
        nextCamera = 0;
    }
    fg::resize();
    dlss::motion::resize();
    if (flip::requested()) flip::resize(chain);
    stereo::resize();
}

HRESULT (STDMETHODCALLTYPE *originalPresent)(IDXGISwapChain*, UINT, UINT);
HRESULT (STDMETHODCALLTYPE *originalPresent1)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
HRESULT (STDMETHODCALLTYPE *originalResize)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
HRESULT (STDMETHODCALLTYPE *originalResize1)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT,
                                             const UINT*, IUnknown* const*);
HRESULT (STDMETHODCALLTYPE *originalColorSpace)(IDXGISwapChain3*, DXGI_COLOR_SPACE_TYPE);

HRESULT STDMETHODCALLTYPE colorSpace(IDXGISwapChain3* chain, DXGI_COLOR_SPACE_TYPE value) {
    if (auto prior = flush(chain); FAILED(prior)) return prior;
    auto hr = originalColorSpace(chain, value);
    if (SUCCEEDED(hr) && presentingQueue(chain)) {
        stereo::colorSpace(value);
        fg::colorSpace(value);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* chain, UINT interval, UINT flags) {
    if (auto prior = flush(chain); prior != S_OK) return prior;
    if (inPresent) return originalPresent(chain, interval, flags);
    inPresent = true;
    const auto display = beforePresent(chain, interval, flags, originalPresent);
    auto hr = display.held ? S_OK : originalPresent(chain, interval, flags);
    afterPresent(chain, flags, display, hr);
    inPresent = false;
    return hr;
}
HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1* chain, UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    if (auto prior = flush(chain); prior != S_OK) return prior;
    if (inPresent) return originalPresent1(chain, interval, flags, p);
    inPresent = true;
    const bool full = !p || (!p->DirtyRectsCount && !p->pScrollRect && !p->pScrollOffset);
    const auto display = beforePresent(chain, interval, flags, full ? originalPresent : nullptr);
    auto hr = display.held ? S_OK : originalPresent1(chain, interval, flags, p);
    afterPresent(chain, flags, display, hr);
    inPresent = false;
    return hr;
}
HRESULT STDMETHODCALLTYPE resize(IDXGISwapChain* chain, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    if (auto prior = flush(chain); FAILED(prior)) return prior;
    beforeResize(chain);
    return originalResize(chain, count, w, h, fmt, flags);
}
HRESULT STDMETHODCALLTYPE resize1(IDXGISwapChain3* chain, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags,
                                  const UINT* masks, IUnknown* const* queues) {
    if (auto prior = flush(chain); FAILED(prior)) return prior;
    beforeResize(chain);
    return originalResize1(chain, count, w, h, fmt, flags, masks, queues);
}

void track(IUnknown* device, IDXGISwapChain* chain, HWND hwnd) {
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain3> sc;
    if (!device || !chain || FAILED(device->QueryInterface(IID_PPV_ARGS(&queue))) ||
        FAILED(chain->QueryInterface(IID_PPV_ARGS(&sc)))) return;
    // DXGI retains the queue and releases it with the chain. No global map
    // or Release interception is needed when the game recreates a window.
    if (FAILED(sc->SetPrivateDataInterface(queueKey, queue.Get()))) return;
    if (hwnd) sc->SetPrivateData(windowKey, sizeof(hwnd), &hwnd);
    fg::meter.track(sc.Get());
    modLog("Tracking swap chain %p on queue %p", sc.Get(), queue.Get());
    stereo::initialize(queue.Get());
    stereo::colorSpace(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    fg::initialize(queue.Get());
    fg::colorSpace(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    if (labRun() || fg::tracking() || dlss::motion::tracking())
        patch(queue.Get(), 10, originalExecute, execute);
    // An unobserved queue cannot retire the private SR guide ring.
    if (dlss::motion::tracking() && originalExecute &&
        (*reinterpret_cast<void***>(queue.Get()))[10] == reinterpret_cast<void*>(execute))
        dlss::motion::track(queue.Get());
    patch(sc.Get(), 8, originalPresent, present);
    patch(sc.Get(), 22, originalPresent1, present1);
    patch(sc.Get(), 13, originalResize, resize);
    patch(sc.Get(), 38, originalColorSpace, colorSpace);
    patch(sc.Get(), 39, originalResize1, resize1);
    if (flip::requested() && originalPresent && originalResize) {
        patch(sc.Get(), 36, originalIndex, currentIndex);
        if (!originalIndex) return;
        flip::track(sc.Get());
        patch(sc.Get(), 9, originalBuffer, getBuffer);
    }
}

HRESULT (STDMETHODCALLTYPE *originalCreate)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
HRESULT (STDMETHODCALLTYPE *originalHwnd)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                          const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

HRESULT STDMETHODCALLTYPE create(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** out) {
    HRESULT hr = originalCreate(factory, device, desc, out);
    if (SUCCEEDED(hr) && out) track(device, *out, desc ? desc->OutputWindow : nullptr);
    return hr;
}
HRESULT STDMETHODCALLTYPE createHwnd(IDXGIFactory2* factory, IUnknown* device, HWND window,
                                     const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs,
                                     IDXGIOutput* output, IDXGISwapChain1** out) {
    HRESULT hr = originalHwnd(factory, device, window, desc, fs, output, out);
    if (SUCCEEDED(hr) && out) track(device, *out, window);
    return hr;
}
}

void attach() {
    // Restrict interception to the game's own IAT. In particular this leaves
    // the system DLLs' and Streamline's internal GetProcAddress calls intact.
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* pe = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    auto dir = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;
    constexpr bool legacy = firefly;
    auto* dll = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; dll->Name; ++dll) {
        auto* module = reinterpret_cast<const char*>(base + dll->Name);
        if (!dll->OriginalFirstThunk || _stricmp(module, legacy ? "kernel32.dll" : "sl.interposer.dll")) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + dll->OriginalFirstThunk);
        auto** slot = reinterpret_cast<void**>(base + dll->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto* name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name;
            if (legacy && std::strcmp(name, "GetProcAddress")) continue;
            auto* next = legacy ? redirect(*slot, originalLookup, lookup) : wrap(name, *slot, false);
            if (next && next != *slot && replace(slot, next)) ++imported;
        }
    }
}

void initialize() {
    static std::once_flag once;
    std::call_once(once, [] {
        modLog(MOD_ID ": dxgi loaded, redirected %u imports", imported);
        graphics::init();
        settings::init();
        eyes::init();
        comfort::init();
        audio::init();
    });
}

void factory(IUnknown* object) {
    ComPtr<IDXGIFactory2> f;
    if (SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&f)))) {
        patch(f.Get(), 10, originalCreate, create);
        patch(f.Get(), 15, originalHwnd, createHwnd);
    }
}
}
