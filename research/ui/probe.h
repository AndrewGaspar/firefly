// Lab-only full-resolution resource census. Compiled with -DFIREFLY_UI_PROBE.
// The command lists used by the engine and Streamline can be wrappers.
// Observe the native implementation behind them and leave every barrier intact.
#pragma once
#include <atomic>
#include "log.h"

namespace ui_probe {
using List = ID3D12GraphicsCommandList;
using Barrier = void (STDMETHODCALLTYPE *)(List*, UINT, const D3D12_RESOURCE_BARRIER*);
inline Barrier original;
inline std::atomic_uint width{}, height{}, remaining{};
constexpr GUID nameKey{0x4cca5fd8,0x921f,0x42c8,{0x85,0x66,0x70,0xca,0xf2,0xa9,0xb7,0x41}};

inline void STDMETHODCALLTYPE barriers(List* list, UINT count, const D3D12_RESOURCE_BARRIER* array) {
    if (remaining.load(std::memory_order_relaxed)) {
        for (UINT i = 0; i < count; ++i) {
            if (array[i].Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) continue;
            auto& t = array[i].Transition;
            if (!t.pResource) continue;
            auto d = t.pResource->GetDesc();
            if (d.Width != width || d.Height != height) continue;
            unsigned n = remaining.load();
            while (n && !remaining.compare_exchange_weak(n, n - 1)) {}
            if (!n) break;
            wchar_t wide[256]{};
            char name[512]{};
            UINT size = sizeof(wide) - sizeof(wchar_t);
            if (SUCCEEDED(t.pResource->GetPrivateData(nameKey, &size, wide)))
                WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof name, nullptr, nullptr);
            modLog("UI pass %u list=%p res=%p format=%u flags=%x state=%x->%x name=%s",
                   n, list, t.pResource, unsigned(d.Format), unsigned(d.Flags),
                   unsigned(t.StateBefore), unsigned(t.StateAfter), name);
        }
    }
    original(list, count, array);
}

inline void arm(List* list, UINT w, UINT h, ID3D12Resource* back) {
    static unsigned frame;
    if (!original) {
        if (!GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0)) return;
        auto** table = *reinterpret_cast<void***>(list);
        auto** slot = &table[26]; // ID3D12GraphicsCommandList::ResourceBarrier
        DWORD prior;
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prior)) return;
        original = reinterpret_cast<Barrier>(*slot);
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(barriers));
        VirtualProtect(slot, sizeof(void*), prior, &prior);
        modLog("UI probe installed on list=%p", list);
    }
    ++frame;
    if (frame == 12 || frame == 250) {
        modLog("UI census frame=%u back=%p", frame, back);
        width = w;
        height = h;
        remaining = 250;
    }
}
}
