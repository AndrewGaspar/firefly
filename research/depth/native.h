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

// Lab-only. Follow the full-resolution depth copy into the rotating D32S8
// pair. Plane zero is known readable because the game just copied it.
namespace native_depth {
using List = ID3D12GraphicsCommandList;
using Resource = ID3D12Resource;
using Location = D3D12_TEXTURE_COPY_LOCATION;
inline void (STDMETHODCALLTYPE *copyRegion)(List*, const Location*, UINT, UINT, UINT,
                                          const Location*, const D3D12_BOX*);
inline void (STDMETHODCALLTYPE *copyResource)(List*, Resource*, Resource*);
inline std::atomic<UINT64> extent{};
inline UINT64 dimensions(UINT64 w, UINT h) { return (w << 32) | h; }

inline bool matches(const D3D12_RESOURCE_DESC& d, UINT64 size) {
    return d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
           d.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT &&
           dimensions(d.Width, d.Height) == size &&
           d.Flags == D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL &&
           d.MipLevels == 1 && d.DepthOrArraySize == 1 && d.SampleDesc.Count == 1;
}

inline void observe(List* list, Resource* dst, Resource* src, const D3D12_BOX* box) {
    const UINT64 size = extent.load(std::memory_order_relaxed);
    if (!size || !src || !dst || src == dst) return;
    const auto d = src->GetDesc();
    // Our own capture writes a typeless, non-depth-stencil texture.
    if (!matches(d, size) || !matches(dst->GetDesc(), size) ||
        list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    if (box && (box->left || box->top || box->front || box->back != 1 ||
                box->right != d.Width || box->bottom != d.Height)) return;
    static std::atomic_uint calls;
    const auto n = ++calls;
    if (n <= 4 || n % 600 == 0)
        modLog("Native depth candidate #%u %p -> %p on %p", n, src, dst, list);
    stereo::capture(list, src, D3D12_RESOURCE_STATE_COPY_SOURCE,
                    UINT(d.Width), d.Height, false, 0.24f, 5000.0f);
}

inline void STDMETHODCALLTYPE region(List* list, const Location* dst, UINT x, UINT y, UINT z,
                                      const Location* src, const D3D12_BOX* box) {
    copyRegion(list, dst, x, y, z, src, box);
    if (!x && !y && !z && dst && src &&
        src->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX &&
        dst->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX &&
        !src->SubresourceIndex && !dst->SubresourceIndex)
        observe(list, dst->pResource, src->pResource, box);
}

inline void STDMETHODCALLTYPE whole(List* list, Resource* dst, Resource* src) {
    copyResource(list, dst, src);
    observe(list, dst, src, nullptr);
}

template<class Fn>
bool watch(void** slot, Fn& original, Fn hook) {
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    auto* expected = *slot;
    original = reinterpret_cast<Fn>(expected);
    auto* previous = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(hook), expected);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return previous == expected;
}

constexpr bool first = std::string_view(MOD_ID) == "firefly";
constexpr bool second = std::string_view(MOD_ID) == "jackson";

inline bool install(List* list) {
    wchar_t value[2]{};
    if ((!first && !second) ||
        !GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) ||
        !GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) ||
        GetEnvironmentVariableW(L"QUIVER_NATIVE_DEPTH", value, 2) != 1 || value[0] != L'1') return false;
    auto** table = *reinterpret_cast<void***>(list);
    if (!watch(table + 16, copyRegion, region) || !watch(table + 17, copyResource, whole))
        return false;
    modLog("Native depth copy research active");
    return true;
}

inline void arm(List* list, UINT w, UINT h, const settings::Settings& options, bool sdr) {
    static const bool installed = install(list);
    const bool capturedSize = first ? (w == 1920 && h == 1080) : (w == 3840 && h == 2160);
    const bool enabled = installed && sdr && capturedSize &&
        graphics::available() && graphics::nativeFgDisabled() &&
        !options.requestedMode() && !options.mfg && !options.prepareMfg &&
        !dlss::gameFrameGenerationEnabled() && !dlss::superResolutionActive();
    extent.store(enabled ? dimensions(w, h) : 0, std::memory_order_relaxed);
}
inline void disable() { extent.store(0, std::memory_order_relaxed); }
}
