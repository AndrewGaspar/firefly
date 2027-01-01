// Verify that the game's last transition to PRESENT names the buffer the
// compositor acquired. This hook and its two marks are lab-only.
#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include "log.h"

namespace target_trace {
using List = ID3D12GraphicsCommandList;
using Resource = ID3D12Resource;
constexpr GUID indexKey{0x45537478, 0x99a0, 0x4028, {0x95, 0x71, 0x79, 0x13, 0xba, 0x13, 0x94, 0x27}};
inline Resource *words, *flag;
inline void (STDMETHODCALLTYPE *original)(List*, UINT, const D3D12_RESOURCE_BARRIER*);

inline void STDMETHODCALLTYPE barriers(List* list, UINT count, const D3D12_RESOURCE_BARRIER* array) {
    original(list, count, array);
    for (UINT i = 0; i < count; ++i) {
        const auto& b = array[i];
        if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || b.Flags == D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY ||
            b.Transition.StateAfter != D3D12_RESOURCE_STATE_PRESENT || !b.Transition.pResource) continue;
        UINT value{}, n = sizeof(value);
        if (FAILED(b.Transition.pResource->GetPrivateData(indexKey, &n, &value)) || !value || value > 16)
            continue;
        // Skip the presenter's own barrier, which restores the same image.
        UINT self{};
        if (SUCCEEDED(list->GetPrivateData(indexKey, &n, &self))) return;
        if (list->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT)
            list->CopyBufferRegion(flag, 20, words, value * 4, 4);
    }
}

inline bool install(List* list, Resource* table, Resource* marker) {
    auto** slot = *reinterpret_cast<void***>(list) + 26;
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    auto* expected = *slot;
    original = reinterpret_cast<decltype(original)>(expected);
    words = table;
    flag = marker;
    auto* previous = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(barriers), expected);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return previous == expected;
}

inline void label(List* list, IDXGISwapChain3* chain, Resource* back, Resource* table, Resource* marker) {
    static const bool installed = install(list, table, marker);
    if (!installed) return;
    UINT own = 1, n = sizeof(own);
    list->SetPrivateData(indexKey, n, &own);
    if (SUCCEEDED(back->GetPrivateData(indexKey, &n, &own))) return;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    if (FAILED(chain->GetDesc1(&desc)) || desc.BufferCount > 16) return;
    for (UINT i = 0; i < desc.BufferCount; ++i) {
        Microsoft::WRL::ComPtr<Resource> image;
        UINT value = i + 1;
        if (SUCCEEDED(chain->GetBuffer(i, IID_PPV_ARGS(&image))))
            image->SetPrivateData(indexKey, sizeof(value), &value);
    }
    modLog("stereo: tracing %u physical backbuffers", desc.BufferCount);
}
}
