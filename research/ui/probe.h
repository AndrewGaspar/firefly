// Lab-only full-resolution resource census. Compiled with -DFIREFLY_UI_PROBE.
// The command lists used by the engine and Streamline can be wrappers.
// Observe the native implementation behind them and leave every barrier intact.
#pragma once
#include <atomic>
#include <cstdio>
#include <string>
#include <wrl/client.h>
#include "log.h"

namespace ui_probe {
constexpr auto sceneFormat = std::string_view(MOD_ID) == "firefly" ?
    DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
using List = ID3D12GraphicsCommandList;
using Barrier = void (STDMETHODCALLTYPE *)(List*, UINT, const D3D12_RESOURCE_BARRIER*);
inline Barrier original;
inline std::atomic_uint width{}, height{}, remaining{};
constexpr GUID nameKey{0x4cca5fd8,0x921f,0x42c8,{0x85,0x66,0x70,0xca,0xf2,0xa9,0xb7,0x41}};

struct Image {
    ID3D12Resource* buffer{};
    UINT64 bytes{};
    uintptr_t source{};
    std::atomic_bool claimed{}, recorded{};
    void capture(List* list, const D3D12_RESOURCE_TRANSITION_BARRIER& transition,
                 const D3D12_RESOURCE_DESC& d) {
        if (claimed.exchange(true)) return;
        source = reinterpret_cast<uintptr_t>(transition.pResource);
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        if (FAILED(list->GetDevice(IID_PPV_ARGS(&device)))) return;
        D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        device->GetCopyableFootprints(&d, 0, 1, 0, &dst.PlacedFootprint, nullptr, nullptr, &bytes);
        D3D12_RESOURCE_DESC b{};
        b.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        b.Width = bytes;
        b.Height = b.MipLevels = b.DepthOrArraySize = b.SampleDesc.Count = 1;
        b.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &b,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer)))) return;
        dst.pResource = buffer;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.pResource = transition.pResource;
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {src.pResource, 0, transition.StateBefore, D3D12_RESOURCE_STATE_COPY_SOURCE};
        original(list, 1, &barrier);
        list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        original(list, 1, &barrier);
        modLog("UI candidate %p %llux%u format=%u pitch=%u size=%llu", src.pResource,
               d.Width, d.Height, d.Format, dst.PlacedFootprint.Footprint.RowPitch, bytes);
        recorded.store(true);
    }
    void save(const wchar_t* name) {
        if (!recorded.load()) return;
        wchar_t dir[MAX_PATH]{};
        UINT size = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", dir, MAX_PATH);
        if (!size || size >= MAX_PATH) return;
        auto path = std::wstring(dir) + L"/" + name;
        void* data;
        if (FAILED(buffer->Map(0, nullptr, &data))) return;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD wrote = 0;
            WriteFile(file, data, DWORD(bytes), &wrote, nullptr);
            CloseHandle(file);
            modLog("UI readback %ls: %lu bytes from %p", name, wrote, reinterpret_cast<void*>(source));
        }
        D3D12_RANGE none{};
        buffer->Unmap(0, &none);
    }
};
inline Image candidate[10];
inline std::atomic_bool reading{};
inline std::atomic<ID3D12Resource*> first{};
inline std::atomic<ID3D12Resource*> second{};
inline std::atomic<ID3D12Resource*> third{};

inline bool alternate(std::atomic<ID3D12Resource*>& one, ID3D12Resource* p) {
    ID3D12Resource* empty{};
    return !one.compare_exchange_strong(empty, p) && empty != p;
}

inline void STDMETHODCALLTYPE barriers(List* list, UINT count, const D3D12_RESOURCE_BARRIER* array) {
    if (remaining.load(std::memory_order_relaxed)) {
        for (UINT i = 0; i < count; ++i) {
            if (array[i].Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) continue;
            auto& t = array[i].Transition;
            if (!t.pResource) continue;
            auto d = t.pResource->GetDesc();
            if (d.Width != width || d.Height != height) continue;
            if (reading && d.Format == sceneFormat &&
                d.Flags == 5 && d.DepthOrArraySize == 1 && d.SampleDesc.Count == 1 &&
                array[i].Flags == D3D12_RESOURCE_BARRIER_FLAG_NONE) {
                if (t.StateBefore == 0xc0 && t.StateAfter == 4) candidate[0].capture(list, t, d);
                if (t.StateBefore == 8 && t.StateAfter == 4)
                    candidate[alternate(first, t.pResource) ? 3 : 1].capture(list, t, d);
                if (t.StateBefore == 8 && t.StateAfter == 0xc0) candidate[2].capture(list, t, d);
                if (t.StateBefore == 4 && t.StateAfter == 0xc0) {
                    int slot = !alternate(second, t.pResource) ? 4 : !alternate(third, t.pResource) ? 5 : 9;
                    candidate[slot].capture(list, t, d);
                }
            }
            if (reading && d.Format == DXGI_FORMAT_R8G8B8A8_UNORM &&
                d.Flags == 1 && d.DepthOrArraySize == 1 && d.SampleDesc.Count == 1 &&
                array[i].Flags == D3D12_RESOURCE_BARRIER_FLAG_NONE &&
                t.StateBefore == 4 && t.StateAfter == 0xc0)
                candidate[6].capture(list, t, d);
            unsigned n = remaining.load();
            while (n && !remaining.compare_exchange_weak(n, n - 1)) {}
            if (!n) break;
            wchar_t wide[256]{};
            char name[512]{};
            UINT size = sizeof(wide) - sizeof(wchar_t);
            if (SUCCEEDED(t.pResource->GetPrivateData(nameKey, &size, wide)))
                WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof name, nullptr, nullptr);
            char stack[128]{};
            if (n > 120 && (d.Format == DXGI_FORMAT_R10G10B10A2_UNORM ||
                            d.Format == DXGI_FORMAT_R8G8B8A8_UNORM)) {
                void* entries[24];
                auto count = CaptureStackBackTrace(1, 24, entries, nullptr);
                auto base = uintptr_t(GetModuleHandleW(nullptr));
                size_t pos = 0;
                for (UINT k = 0; k < count && pos + 12 < sizeof(stack); ++k) {
                    auto rva = uintptr_t(entries[k]) - base;
                    if (rva < 0x4000000)
                        pos += std::snprintf(stack + pos, sizeof(stack) - pos, " %x", unsigned(rva));
                }
            }
            modLog("UI pass %u list=%p res=%p format=%u flags=%x state=%x->%x name=%s callers=%s",
                   n, list, t.pResource, unsigned(d.Format), unsigned(d.Flags),
                   unsigned(t.StateBefore), unsigned(t.StateAfter), name, stack);
        }
    }
    original(list, count, array);
}

inline bool trigger(unsigned frame, ULONGLONG start) {
    static const bool manual = GetEnvironmentVariableW(L"QUIVER_UI_MANUAL", nullptr, 0) != 0;
    if (!manual) return GetTickCount64() - start >= 20000;
    if (frame % 16) return false;
    wchar_t dir[MAX_PATH]{};
    UINT size = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", dir, MAX_PATH);
    if (!size || size >= MAX_PATH) return false;
    auto path = std::wstring(dir) + L"/ui.capture";
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

inline void arm(List* list, UINT w, UINT h, ID3D12Resource* back) {
    static const auto start = GetTickCount64();
    static unsigned frame, sample;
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
    if (!sample && trigger(frame, start)) sample = frame;
    if (frame == 12 || frame == sample) {
        modLog("UI census frame=%u back=%p", frame, back);
        width = w;
        height = h;
        reading = frame == sample;
        remaining = 250;
    }
    if (sample && (frame == sample + 1 || frame == sample + 2)) {
        D3D12_RESOURCE_TRANSITION_BARRIER t{};
        t.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        t.pResource = back;
        candidate[6 + frame - sample].capture(list, t, back->GetDesc());
    }
    if (sample && frame == sample + 50) {
        candidate[0].save(L"ui-c0-4.raw");
        candidate[1].save(L"ui-8-4.raw");
        candidate[2].save(L"ui-8-c0.raw");
        candidate[3].save(L"ui-8-4b.raw");
        candidate[4].save(L"ui-4-c0.raw");
        candidate[5].save(L"ui-4-c0b.raw");
        candidate[6].save(L"ui-rgba8.raw");
        candidate[7].save(L"ui-final.raw");
        candidate[8].save(L"ui-final2.raw");
        candidate[9].save(L"ui-4-c0c.raw");
    }
}
}
