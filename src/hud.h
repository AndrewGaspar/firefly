// Observe the transition before the final UI render pass. Leave all other
// command lists and resources alone, including the compositor's own copies.
#pragma once
#include <atomic>
#include <string_view>
#include "graphics.h"
#include "log.h"

namespace hud {
using List = ID3D12GraphicsCommandList;
using Barriers = void (STDMETHODCALLTYPE *)(List*, UINT, const D3D12_RESOURCE_BARRIER*);
using Copy = void (*)(List*, ID3D12Resource*, Barriers, D3D12_RESOURCE_STATES);
inline Barriers original;
inline Copy capture;
inline std::atomic<UINT64> extent{};
constexpr GUID sceneKey{0xf824037d, 0xcf1e, 0x4486, {0xb0, 0x21, 0xd1, 0xf2, 0x55, 0xf0, 0xc9, 0x0b}};

constexpr bool first = std::string_view(MOD_ID) == "firefly";
constexpr auto format = first ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto before = first ? D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr auto after = first ? D3D12_RESOURCE_STATE_RENDER_TARGET : D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;

inline UINT64 dimensions(UINT64 w, UINT h) { return (w << 32) | h; }

// Some views omit the shader read immediately before drawing the HUD.
// Several unrelated targets transition directly from UAV to RTV. Require
// the same resource object to have already taken the known scene path.
inline bool identify(ID3D12Resource* resource, bool primary) {
    UINT value = 0, size = sizeof(value);
    if (FAILED(resource->GetPrivateData(sceneKey, &size, &value))) value = 0;
    if (primary && !value) {
        value = 1;
        if (SUCCEEDED(resource->SetPrivateData(sceneKey, sizeof(value), &value)))
            modLog("stereo: tagged HUD scene %p", resource);
    } else if (!primary && value == 1) {
        value = 2;
        if (SUCCEEDED(resource->SetPrivateData(sceneKey, sizeof(value), &value)))
            modLog("stereo: alternate HUD transition %p", resource);
    }
    return primary || value != 0;
}

inline void STDMETHODCALLTYPE barriers(List* list, UINT count, const D3D12_RESOURCE_BARRIER* array) {
    const UINT64 screen = extent.load(std::memory_order_relaxed);
    if (screen) {
        for (UINT i = 0; i < count; ++i) {
            const auto& b = array[i];
            if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION ||
                b.Flags != D3D12_RESOURCE_BARRIER_FLAG_NONE) continue;
            const auto& t = b.Transition;
            bool primary = t.StateBefore == before && t.StateAfter == after;
            bool alternate = t.StateBefore == D3D12_RESOURCE_STATE_UNORDERED_ACCESS &&
                             t.StateAfter == D3D12_RESOURCE_STATE_RENDER_TARGET;
            if ((!primary && !alternate) || !t.pResource ||
                list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) continue;
            const auto d = t.pResource->GetDesc();
            if (d.Format == format && d.MipLevels == 1 &&
                d.Flags == (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) &&
                dimensions(d.Width, d.Height) == screen &&
                d.DepthOrArraySize == 1 && d.SampleDesc.Count == 1 &&
                identify(t.pResource, primary))
                capture(list, t.pResource, original, t.StateBefore);
        }
    }
    original(list, count, array);
}

inline bool install(List* list, Copy fn) {
    wchar_t value[2]{};
    const auto n = GetEnvironmentVariableW(L"QUIVER_STEREO_HUD", value, 2);
    if (n == 1 && value[0] == L'0') return false;
    auto** table = *reinterpret_cast<void***>(list);
    auto** slot = &table[26]; // ID3D12GraphicsCommandList::ResourceBarrier
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    auto* expected = *slot;
    original = reinterpret_cast<Barriers>(expected);
    capture = fn;
    auto* result = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(barriers), expected);
    VirtualProtect(slot, sizeof(void*), old, &old);
    if (result != expected) return false;
    modLog("stereo: HUD protection installed, format=%u", unsigned(format));
    return true;
}

inline bool enable(List* list, UINT w, UINT h, Copy fn) {
    // Graphics snapshot publication requires an executable recognized by the
    // game-specific hooks. Only enable on the tested 16:9 SDR render path.
    if (w * 9 != h * 16 || !graphics::available() || !graphics::nativeFgDisabled()) return false;
    static const bool installed = install(list, fn);
    if (!installed) return false;
    extent.store(dimensions(w, h), std::memory_order_relaxed);
    return true;
}

inline void disable() { extent.store(0, std::memory_order_relaxed); }
}
