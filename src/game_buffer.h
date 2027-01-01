// Some engine runs write the next logical flip buffer while DXGI still
// presents the preceding one. Observe the game's final transition instead
// of inferring the rendered image from the physical presentation index.
#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <atomic>
#include "log.h"

namespace game_buffer {
using List = ID3D12GraphicsCommandList;
using Resource = ID3D12Resource;
using Barriers = void (STDMETHODCALLTYPE *)(List*, UINT, const D3D12_RESOURCE_BARRIER*);
using Capture = void (*)(List*, Resource*, UINT, Barriers);
constexpr GUID indexKey{0x45537478, 0x99a0, 0x4028, {0x95, 0x71, 0x79, 0x13, 0xba, 0x13, 0x94, 0x27}};
inline Barriers original;
inline Capture capture;
inline std::atomic_bool enabled{};

inline void STDMETHODCALLTYPE barriers(List* list, UINT count, const D3D12_RESOURCE_BARRIER* array) {
    original(list, count, array);
    if (!enabled.load(std::memory_order_relaxed)) return;
    for (UINT i = 0; i < count; ++i) {
        const auto& b = array[i];
        if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || b.Flags == D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY ||
            b.Transition.StateAfter != D3D12_RESOURCE_STATE_PRESENT || !b.Transition.pResource) continue;
        UINT value{}, n = sizeof(value);
        if (FAILED(b.Transition.pResource->GetPrivateData(indexKey, &n, &value)) || !value || value > 16)
            continue;
        bool terminal = true;
        for (UINT j = i + 1; j < count; ++j)
            if (array[j].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION &&
                array[j].Transition.pResource == b.Transition.pResource) terminal = false;
        if (!terminal) continue;
        UINT self{};
        if (SUCCEEDED(list->GetPrivateData(indexKey, &n, &self))) return;
        if (list->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT)
            capture(list, b.Transition.pResource, value, original);
    }
}

inline bool install(List* list, Capture fn) {
    auto** slot = *reinterpret_cast<void***>(list) + 26;
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    auto* expected = *slot;
    original = reinterpret_cast<Barriers>(expected);
    capture = fn;
    auto* previous = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(barriers), expected);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return previous == expected;
}

inline bool label(List* list, IDXGISwapChain3* chain, Resource* back, Capture fn, bool virtualized) {
    static const bool installed = install(list, fn);
    if (!installed) return false;
    UINT own = 1, n = sizeof(own);
    if (FAILED(list->SetPrivateData(indexKey, n, &own))) return false;
    // flip::buffer labels the images returned to the game. The physical
    // blit may come from a different index and must not replace that copy.
    if (virtualized) return true;
    if (SUCCEEDED(back->GetPrivateData(indexKey, &n, &own))) return true;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    if (FAILED(chain->GetDesc1(&desc)) || desc.BufferCount > 16) return false;
    for (UINT i = 0; i < desc.BufferCount; ++i) {
        Microsoft::WRL::ComPtr<Resource> image;
        UINT value = i + 1;
        if (FAILED(chain->GetBuffer(i, IID_PPV_ARGS(&image))) ||
            FAILED(image->SetPrivateData(indexKey, sizeof(value), &value))) return false;
    }
    modLog("stereo: following %u game backbuffers", desc.BufferCount);
    return true;
}
}
