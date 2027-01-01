#pragma once
#ifdef QUIVER_DEPTH_PROBE
#error Build either the depth census or the native copy experiment, not both
#endif
#include "dlss.h"
#include "graphics.h"
#include "log.h"
#include "settings.h"
#include "stereo.h"
#include <atomic>
#include <string_view>

// Part I, isolated research proxy. The game's stencil copy follows an
// all-subresources transition. Depth in plane zero can be copied while
// the game consumes the stencil in plane one.
namespace native_depth {
using List = ID3D12GraphicsCommandList;
using Location = D3D12_TEXTURE_COPY_LOCATION;
using Region = void (STDMETHODCALLTYPE *)(List*, const Location*, UINT, UINT, UINT,
                                           const Location*, const D3D12_BOX*);
inline Region original;
inline std::atomic<UINT64> extent{};
inline UINT64 dimensions(UINT64 w, UINT h) { return (w << 32) | h; }

inline void STDMETHODCALLTYPE region(List* list, const Location* dst, UINT x, UINT y, UINT z,
                                      const Location* src, const D3D12_BOX* box) {
    original(list, dst, x, y, z, src, box);
    const UINT64 size = extent.load(std::memory_order_relaxed);
    if (!size || x || y || z || !dst || !src ||
        src->Type != D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX ||
        dst->Type != D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX ||
        src->SubresourceIndex != 1 || dst->SubresourceIndex != 1 ||
        !src->pResource || !dst->pResource || list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT)
        return;
    auto a = src->pResource->GetDesc();
    auto b = dst->pResource->GetDesc();
    if (a.Format != DXGI_FORMAT_D32_FLOAT_S8X24_UINT || b.Format != a.Format ||
        dimensions(a.Width, a.Height) != size || b.Width != a.Width || b.Height != a.Height ||
        a.Flags != D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL ||
        b.Flags != (D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
        a.MipLevels != 1 || a.DepthOrArraySize != 1 || a.SampleDesc.Count != 1 ||
        b.MipLevels != 1 || b.DepthOrArraySize != 1 || b.SampleDesc.Count != 1) return;
    if (box && (box->left || box->top || box->front || box->back != 1 ||
                box->right != a.Width || box->bottom != a.Height)) return;
    static std::atomic_uint calls;
    const auto n = ++calls;
    if (n <= 4 || n % 1200 == 0)
        modLog("Native depth candidate #%u %p -> %p on %p", n, src->pResource, dst->pResource, list);
    stereo::capture(list, src->pResource, D3D12_RESOURCE_STATE_COPY_SOURCE,
                    UINT(a.Width), a.Height, false, 0.24f, 5000.0f);
}

inline bool install(List* list) {
    wchar_t value[2]{};
    if (std::string_view(MOD_ID) != "firefly" ||
        !GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) ||
        !GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) ||
        GetEnvironmentVariableW(L"QUIVER_NATIVE_DEPTH", value, 2) != 1 || value[0] != L'1') return false;
    auto** slot = *reinterpret_cast<void***>(list) + 16; // CopyTextureRegion
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    auto* expected = *slot;
    original = reinterpret_cast<Region>(expected);
    auto* previous = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(region), expected);
    VirtualProtect(slot, sizeof(void*), old, &old);
    if (previous != expected) return false;
    modLog("Native depth copy research active");
    return true;
}

inline void arm(List* list, UINT w, UINT h, const settings::Settings& options, bool sdr) {
    static const bool installed = install(list);
    const bool enabled = installed && sdr && w == 1920 && h == 1080 &&
        graphics::available() && graphics::nativeFgDisabled() &&
        !options.requestedMode() && !options.mfg && !options.prepareMfg &&
        !dlss::gameFrameGenerationEnabled() && !dlss::superResolutionActive();
    extent.store(enabled ? dimensions(w, h) : 0, std::memory_order_relaxed);
}
inline void disable() { extent.store(0); }
}
