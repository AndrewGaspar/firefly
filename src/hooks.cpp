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
#include <utility>

#include "hooks.h"
#include "dlss.h"
#include "log.h"
#include "settings.h"
#include "stereo.h"

namespace hooks {
namespace {
using Microsoft::WRL::ComPtr;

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
    unsigned char inverted;
};
struct Resource2 { Header header; Resource value; };
struct Constants2 { Header header; Camera value; };
struct Viewport { Header header; UINT id; };
struct Tag {
    Header header;
    const Resource2* resource;
    UINT type, lifetime;
    Extent extent;
};
static_assert(sizeof(Header) == 32 && sizeof(Tag) == 64);
static_assert(offsetof(Resource, native) == 8 && offsetof(Resource, state) == 32);
static_assert(offsetof(Camera, nearZ) == 392 && offsetof(Camera, inverted) == 412);

constexpr UINT dlssFeature = 0, depthTag = 0;
constexpr GUID tagType{0x4c6a5aad,0xb445,0x496c,{0x87,0xff,0x1a,0xf3,0x84,0x5b,0xe6,0x53}};
constexpr GUID viewType{0x171b6435,0x9b3c,0x4fc8,{0x99,0x94,0xfb,0xe5,0x25,0x69,0xaa,0xa4}};
constexpr GUID queueKey{0x6ac1eb0a,0x99e4,0x41c0,{0x88,0xc1,0x59,0x26,0x28,0x2e,0xaf,0x9d}};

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
};

// These games use a single scene viewport. Refuse mismatches if another
// viewport interrupts it. Never reuse a tag after its evaluation or a resize.
std::mutex frameLock;
Depth pending;
Projection projection;
std::atomic<ID3D12CommandList*> firstList;

void setCamera(const Camera* camera, UINT viewport) {
    if (!camera) return;
    std::lock_guard guard(frameLock);
    static bool logged;
    if (!logged) {
        modLog("SL camera viewport=%u near=%g far=%g inverted=%u fov=%g aspect=%g projection[10,11,14]=%g,%g,%g",
               viewport, camera->nearZ, camera->farZ, camera->inverted, camera->fov,
               camera->aspect, camera->transforms[0][10], camera->transforms[0][11],
               camera->transforms[0][14]);
        logged = true;
    }
    projection = {camera->nearZ, camera->farZ, camera->inverted == 1, viewport};
}

Depth depthOf(const Resource* r, Extent e, UINT viewport) {
    if (!r || r->type || !r->native || r->state == UINT_MAX || e.left || e.top) return {};
    return {r->native, r->state, e, viewport};
}

void setDepth(Depth d) {
    std::lock_guard guard(frameLock);
    pending = d;
}

void capture(ID3D12GraphicsCommandList* list, UINT viewport, const Depth* local = nullptr) {
    Depth d;
    Projection p;
    {
        std::lock_guard guard(frameLock);
        d = local ? *local : pending;
        pending = {};
        p = projection;
    }
    static std::atomic<unsigned> probes;
    if (probes.fetch_add(1, std::memory_order_relaxed) < 3) {
        modLog("SL eval viewport=%u list=%p type=%d depth=%p state=%#x extent=%ux%u viewport=%u",
               viewport, list, list ? int(list->GetType()) : -1, d.texture, d.state,
               d.extent.width, d.extent.height, d.viewport);
        if (list) firstList.store(list);
    }
    if (!list || !d.texture || d.viewport != viewport || p.viewport != viewport ||
        !settings::get().enabled) return;
    stereo::capture(list, d.texture, D3D12_RESOURCE_STATES(d.state),
                    d.extent.width, d.extent.height, p.inverted, p.nearZ, p.farZ);
}

// SL 1.4.7
bool (*originalTag1)(const Resource*, UINT, UINT, const Extent*);
bool (*originalCamera1)(const Camera*, UINT, UINT);
bool (*originalEval1)(ID3D12GraphicsCommandList*, UINT, UINT, UINT);

bool tag1(const Resource* resource, UINT type, UINT viewport, const Extent* extent) {
    const bool ok = originalTag1(resource, type, viewport, extent);
    if (type == depthTag) setDepth(ok ? depthOf(resource, extent ? *extent : Extent{}, viewport) : Depth{});
    return ok;
}
bool camera1(const Camera* camera, UINT frame, UINT viewport) {
    setCamera(camera, viewport);
    return originalCamera1(camera, frame, viewport);
}
bool eval1(ID3D12GraphicsCommandList* list, UINT feature, UINT frame, UINT viewport) {
    if (feature == dlssFeature) {
        dlss::beforeEvaluate();
        capture(list, viewport);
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
            if (t.header.type != tagType || t.type != depthTag) continue;
            Depth d = depthOf(t, view->id);
            if (t.lifetime == 0) capture(list, view->id, &d);
            else setDepth(d);
        }
    }
    int result = originalTag2(view, tags, count, list);
    if (result != 0) setDepth({});
    return result;
}
int camera2(const Constants2* camera, const void* frame, const Viewport* view) {
    if (camera && view) setCamera(&camera->value, view->id);
    return originalCamera2(camera, frame, view);
}
int eval2(UINT feature, const void* frame, const Header** inputs, UINT count,
          ID3D12GraphicsCommandList* list) {
    if (feature == dlssFeature) {
        dlss::beforeEvaluate();
        const Tag* local = nullptr;
        UINT viewport = 0;
        for (UINT i = 0; inputs && i < count; ++i) {
            const Header* h = inputs[i];
            if (!h) continue;
            if (h->type == viewType) viewport = reinterpret_cast<const Viewport*>(h)->id;
            if (h->type == tagType) {
                auto* tag = reinterpret_cast<const Tag*>(h);
                if (tag->type == depthTag) local = tag;
            }
        }
        Depth d = local ? depthOf(*local, viewport) : Depth{};
        capture(list, viewport, local ? &d : nullptr);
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
    // Confirm evaluation and presentation use the same queue in lab logs.
    if (auto* target = firstList.load(std::memory_order_relaxed)) {
        for (UINT i = 0; i < count; ++i) {
            if (lists[i] == target) {
                modLog("SL eval list %p submitted on queue %p", target, queue);
                firstList.store(nullptr);
                break;
            }
        }
    }
    originalExecute(queue, count, lists);
}

ComPtr<ID3D12CommandQueue> presentingQueue(IDXGISwapChain* chain) {
    ComPtr<ID3D12CommandQueue> queue;
    UINT size = sizeof(void*);
    chain->GetPrivateData(queueKey, &size, queue.GetAddressOf());
    return queue;
}

void beforePresent(IDXGISwapChain* chain, UINT flags) {
    if (flags & DXGI_PRESENT_TEST) return;
    auto queue = presentingQueue(chain);
    if (!queue) return;
    settings::poll();
    dlss::beforePresent();
    auto s = settings::get();
    settings::report(stereo::present(chain, queue.Get(), s.enabled ? s.separation : 0.0f,
                                     s.convergence, s.swapEyes));
}

void beforeResize(IDXGISwapChain* chain) {
    if (!presentingQueue(chain)) return;
    setDepth({});
    stereo::resize();
}

HRESULT (STDMETHODCALLTYPE *originalPresent)(IDXGISwapChain*, UINT, UINT);
HRESULT (STDMETHODCALLTYPE *originalPresent1)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
HRESULT (STDMETHODCALLTYPE *originalResize)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
HRESULT (STDMETHODCALLTYPE *originalResize1)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT,
                                             const UINT*, IUnknown* const*);

HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* chain, UINT interval, UINT flags) {
    beforePresent(chain, flags);
    return originalPresent(chain, interval, flags);
}
HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1* chain, UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    beforePresent(chain, flags);
    return originalPresent1(chain, interval, flags, p);
}
HRESULT STDMETHODCALLTYPE resize(IDXGISwapChain* chain, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    beforeResize(chain);
    return originalResize(chain, count, w, h, fmt, flags);
}
HRESULT STDMETHODCALLTYPE resize1(IDXGISwapChain3* chain, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags,
                                  const UINT* masks, IUnknown* const* queues) {
    beforeResize(chain);
    return originalResize1(chain, count, w, h, fmt, flags, masks, queues);
}

void track(IUnknown* device, IDXGISwapChain* chain) {
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain3> sc;
    if (!device || !chain || FAILED(device->QueryInterface(IID_PPV_ARGS(&queue))) ||
        FAILED(chain->QueryInterface(IID_PPV_ARGS(&sc)))) return;
    // DXGI retains the queue and releases it with the chain. No global map
    // or Release interception is needed when the game recreates a window.
    if (FAILED(sc->SetPrivateDataInterface(queueKey, queue.Get()))) return;
    modLog("Tracking swap chain %p on queue %p", sc.Get(), queue.Get());
    patch(queue.Get(), 10, originalExecute, execute);
    patch(sc.Get(), 8, originalPresent, present);
    patch(sc.Get(), 22, originalPresent1, present1);
    patch(sc.Get(), 13, originalResize, resize);
    patch(sc.Get(), 39, originalResize1, resize1);
}

HRESULT (STDMETHODCALLTYPE *originalCreate)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
HRESULT (STDMETHODCALLTYPE *originalHwnd)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                          const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

HRESULT STDMETHODCALLTYPE create(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** out) {
    HRESULT hr = originalCreate(factory, device, desc, out);
    if (SUCCEEDED(hr) && out) track(device, *out);
    return hr;
}
HRESULT STDMETHODCALLTYPE createHwnd(IDXGIFactory2* factory, IUnknown* device, HWND window,
                                     const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs,
                                     IDXGIOutput* output, IDXGISwapChain1** out) {
    HRESULT hr = originalHwnd(factory, device, window, desc, fs, output, out);
    if (SUCCEEDED(hr) && out) track(device, *out);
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
    bool legacy = !std::strcmp(MOD_ID, "firefly");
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
        settings::init();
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
