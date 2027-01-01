#include "flip.h"
#include "log.h"
#include <wrl/client.h>
#include <algorithm>
#include <mutex>
#include <new>
#include <string_view>

namespace flip {
namespace {
using Microsoft::WRL::ComPtr;
using Texture = ComPtr<ID3D12Resource>;
constexpr UINT count = 3;
constexpr auto display = D3D12_RESOURCE_STATE_PRESENT;

struct Slot {
    Texture image;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    UINT64 submitted{};
};

struct Ring {
    Slot slots[count];
    ComPtr<ID3D12Fence> fence;
    UINT current{}, acquired{};
    UINT64 serial{};

    bool complete(UINT64 value) const {
        for (unsigned i = 0; i < 500; ++i) {
            auto done = fence->GetCompletedValue();
            if (done == UINT64_MAX) return false;
            if (done >= value) return true;
            Sleep(1);
        }
        return false;
    }

    // Construct the entire logical chain before returning its first texture.
    // A failed allocation must never mix real and virtual images.
    bool create(IDXGISwapChain3* chain, ID3D12Resource* physical) {
        DXGI_SWAP_CHAIN_DESC1 desc{};
        if (FAILED(chain->GetDesc1(&desc)) || desc.BufferCount != count) return false;
        auto d = physical->GetDesc();
        if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
            d.DepthOrArraySize != 1 || d.MipLevels != 1 || d.SampleDesc.Count != 1 ||
            !(d.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return false;
        ComPtr<ID3D12Device> device;
        if (FAILED(physical->GetDevice(IID_PPV_ARGS(&device))) ||
            FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        d.Alignment = 0;
        for (auto& slot : slots) {
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, display,
                                                        nullptr, IID_PPV_ARGS(&slot.image))) ||
                FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                       IID_PPV_ARGS(&slot.allocator))) ||
                FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator.Get(),
                                                  nullptr, IID_PPV_ARGS(&slot.list))) ||
                FAILED(slot.list->Close())) return false;
        }
        // The game's initial index matches the real swap chain. Its next
        // index advances once per game frame, including non-generated frames.
        modLog("Virtual back buffers: %llux%u fmt=%u flags=%#x current=%u", d.Width, d.Height,
               unsigned(d.Format), unsigned(d.Flags), current);
        return true;
    }

    bool copy(IDXGISwapChain3* chain, ID3D12CommandQueue* queue) {
        auto& slot = slots[current];
        auto* list = slot.list.Get();
        Texture back;
        const auto physical = chain->GetCurrentBackBufferIndex();
        if (FAILED(chain->GetBuffer(physical, IID_PPV_ARGS(&back))) ||
            !complete(slot.submitted) || FAILED(slot.allocator->Reset()) ||
            FAILED(list->Reset(slot.allocator.Get(), nullptr))) return false;
        D3D12_RESOURCE_BARRIER barriers[2]{};
        barriers[0].Transition = {slot.image.Get(), 0, display, D3D12_RESOURCE_STATE_COPY_SOURCE};
        barriers[1].Transition = {back.Get(), 0, display, D3D12_RESOURCE_STATE_COPY_DEST};
        list->ResourceBarrier(2, barriers);
        list->CopyResource(back.Get(), slot.image.Get());
        for (auto& b : barriers) std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(2, barriers);
        if (FAILED(list->Close())) return false;
        ID3D12CommandList* batch[]{list};
        queue->ExecuteCommandLists(1, batch);
        slot.submitted = ++serial;
        if (FAILED(queue->Signal(fence.Get(), slot.submitted))) return false;
        if (serial <= 3 || serial % 600 == 0)
            modLog("Virtual frame %llu buffer %u -> %u, acquired mask=%#x", serial, current, physical, acquired);
        return true;
    }
};

// Only the main window has a ring. DXGI owns the chain. No references to
// physical back buffers escape the copy, even while waiting for a resize.
std::mutex mutex;
IDXGISwapChain3* tracked;
Ring* ring;
bool attempted;

void clear() {
    if (ring) {
        if (ring->complete(ring->serial)) delete ring;
        else modLog("Virtual buffers: fence timeout, retaining in-flight images");
    }
    ring = nullptr;
    attempted = false;
}
}

bool requested() {
#ifdef LATEST_DLSS
    static const bool enabled = [] {
        char value[4]{};
        return std::string_view(MOD_ID) == "firefly" &&
               GetEnvironmentVariableA("QUIVER_LAB", nullptr, 0) &&
               GetEnvironmentVariableA("QUIVER_LAB_RUN_DIR", nullptr, 0) &&
               GetEnvironmentVariableA("FIREFLY_FG_PROXY", value, sizeof value) == 1 && value[0] == '1';
    }();
    return enabled;
#else
    return false;
#endif
}

void track(IDXGISwapChain3* chain) {
    std::lock_guard guard(mutex);
    if (chain == tracked) return;
    clear();
    tracked = chain;
}

bool buffer(IDXGISwapChain* chain, UINT i, REFIID iid, void** out, HRESULT& hr) {
    if (!out || !*out || i >= count) return false;
    // Obtain the initial index before taking the lock (the index is hooked).
    ComPtr<IDXGISwapChain3> sc;
    if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&sc)))) return false;
    UINT initial = sc->GetCurrentBackBufferIndex();
    std::lock_guard guard(mutex);
    if (tracked != chain) return false;
    if (!attempted) {
        attempted = true;
        Texture physical;
        if (initial >= count ||
            FAILED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&physical)))) return false;
        auto* staged = new (std::nothrow) Ring;
        if (!staged) return false;
        staged->current = initial;
        if (!staged->create(tracked, physical.Get())) {
            modLog("Virtual buffers unavailable for this swap chain, leaving it unchanged");
            delete staged;
            return false;
        }
        ring = staged;
    }
    if (!ring) return false;
    static_cast<IUnknown*>(*out)->Release();
    *out = nullptr;
    hr = ring->slots[i].image->QueryInterface(iid, out);
    if (SUCCEEDED(hr)) ring->acquired |= 1u << i;
    return true;
}

UINT index(IDXGISwapChain3* chain, UINT physical) {
    std::lock_guard guard(mutex);
    return chain == tracked && ring ? ring->current : physical;
}

bool blit(IDXGISwapChain* chain, ID3D12CommandQueue* queue) {
    std::lock_guard guard(mutex);
    if (chain != tracked || !ring) return false;
    if (!(ring->acquired & (1u << ring->current)) || !ring->copy(tracked, queue)) {
        static bool logged;
        if (!logged) modLog("Virtual buffers: frame copy failed");
        logged = true;
        return false;
    }
    return ring->acquired == (1u << count) - 1;
}

void advance(IDXGISwapChain* chain, HRESULT hr) {
    std::lock_guard guard(mutex);
    if (chain == tracked && ring && hr == S_OK) ring->current = (ring->current + 1) % count;
}

void resize(IDXGISwapChain* chain) {
    std::lock_guard guard(mutex);
    if (chain == tracked) clear();
}
}
