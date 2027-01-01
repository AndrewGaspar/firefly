// Optional command telemetry and lab-only camera constant substitution.
#include "replay.h"
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_set>
#include <cstring>
#include "resources.h"
#include "eyes.h"
#include "pair.h"

namespace replay {
namespace {
using Microsoft::WRL::ComPtr;
using List = ID3D12GraphicsCommandList;
using Resource = ID3D12Resource;
using Gpu = D3D12_GPU_VIRTUAL_ADDRESS;

struct Stats {
    unsigned commands[81]{}, queues[4]{};
    std::map<std::pair<unsigned, unsigned>, unsigned> roots;
    std::map<unsigned, unsigned> sizes;
    unsigned long long frame{};
    unsigned samples{}, mapped{}, cameras{}, positions{};
    struct Pending {
        unsigned call, root, bytes;
        Gpu address;
        UINT64 generation;
    };
    std::unordered_set<Gpu> seen;
    std::vector<Pending> pending;
    std::array<float, 3> xyz{};
    std::array<float, 0x240 / 4> transforms{};
    Descriptors descriptors;
    std::map<std::pair<unsigned, unsigned>, unsigned> matches;
    unsigned matrices{};
    float mx{}, my{};
};
UINT stride;
std::atomic<bool> sampling;
std::mutex guard;
FILE *logFile;
Stats stats;
std::atomic<bool> tracked;
bool eyeMode, pairMode;
Pair pair;
struct Candidate {
    unsigned bytes;
    UINT64 frame, generation;
};
struct Experiment {
    UINT64 frame{};
    int mm{};
    Eye eye{}, other{};
    std::map<Gpu, Candidate> views;
    unsigned writes{}, matched{}, changes{}, mask{};
    std::map<std::pair<unsigned, unsigned>, unsigned> callers;
};
Experiment experiment;

struct Memory {
    void *data;
    UINT64 size;
    Resource *source;
    UINT64 generation;
};
std::map<Gpu, Memory> uploads;
constexpr GUID lifetime{0x75361d81, 0x3528, 0x40c2, {0x8e, 0xaf, 0x19, 0x6b, 0x82, 0x31, 0x5b, 0xd0}};

// Forget an outstanding CPU mapping even if a game relies on Release to unmap it.
struct Lifetime final : IUnknown {
    std::atomic<ULONG> refs{1};
    Gpu va;
    Resource *object;
    Lifetime(Gpu va, Resource *object) : va(va), object(object) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown))
            return E_NOINTERFACE;
        *out = static_cast<IUnknown *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        auto left = --refs;
        if (!left) {
            std::lock_guard lock(guard);
            auto it = uploads.find(va);
            if (it != uploads.end() && it->second.source == object)
                uploads.erase(it);
            delete this;
        }
        return left;
    }
};

template <class O, class F> void patch(O *object, unsigned index, F &original, F replacement) {
    if (original)
        return;
    auto slot = *reinterpret_cast<void ***>(object) + index;
    DWORD old;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old))
        return;
    original = reinterpret_cast<F>(*slot);
    InterlockedExchangePointer(slot, reinterpret_cast<void *>(replacement));
    VirtualProtect(slot, sizeof(*slot), old, &old);
}

HRESULT(STDMETHODCALLTYPE *originalMap)(Resource *, UINT, const D3D12_RANGE *, void **);
void(STDMETHODCALLTYPE *originalUnmap)(Resource *, UINT, const D3D12_RANGE *);
HRESULT STDMETHODCALLTYPE map(Resource *res, UINT sub, const D3D12_RANGE *read, void **out) {
    HRESULT hr = originalMap(res, sub, read, out);
    if (FAILED(hr) || !out || !*out || sub != 0)
        return hr;
    auto d = res->GetDesc();
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER)
        return hr;
    auto va = res->GetGPUVirtualAddress();
    if (!va)
        return hr;
    auto *ticket = new Lifetime(va, res);
    if (SUCCEEDED(res->SetPrivateDataInterface(lifetime, ticket))) {
        std::lock_guard lock(guard);
        static UINT64 generation;
        uploads[va] = {*out, d.Width, res, ++generation};
    }
    ticket->Release();
    return hr;
}
void STDMETHODCALLTYPE unmap(Resource *res, UINT sub, const D3D12_RANGE *written) {
    if (!sub)
        res->SetPrivateData(lifetime, 0, nullptr);
    originalUnmap(res, sub, written);
}

// CBV allocation can precede initialization. Retain identifiers until the
// next global setup, then inspect only the mapped generation we observed.
void record(unsigned call, unsigned root, Gpu address, UINT bytes, UINT64 dst = 0) {
    auto &s = stats;
    ++s.roots[{call, root}];
    if (dst)
        s.descriptors.views[dst] = address;
    if (s.samples >= 3000 || !s.seen.insert(address).second)
        return;
    ++s.samples;
    auto it = uploads.upper_bound(address);
    if (it == uploads.begin())
        return;
    --it;
    auto delta = address - it->first;
    if (delta >= it->second.size || delta % 16)
        return;
    s.pending.push_back({call, root, bytes, address, it->second.generation});
}

// The lock excludes Unmap or resource destruction mid-read. Log matches,
// never data or addresses from game buffers.
void inspect(const Stats::Pending &candidate) {
    auto &s = stats;
    auto [call, root, bytes, address, generation] = candidate;
    auto it = uploads.upper_bound(address);
    if (it == uploads.begin())
        return;
    --it;
    if (it->second.generation != generation)
        return;
    auto delta = address - it->first;
    ++s.mapped;
    auto src = reinterpret_cast<const float *>(static_cast<const BYTE *>(it->second.data) + delta);
    auto end = (std::min<UINT64>)(it->second.size - delta, bytes) / 4;
    auto projections = s.cameras, positions = s.positions, matrices = s.matrices;
    for (UINT64 i = 0; i + 4 <= end; i += 4) {
        if (i + 16 <= end && s.xyz[0] != 0) {
            for (unsigned j = 0; j < s.transforms.size(); j += 16) {
                const auto *candidate = s.transforms.data() + j;
                if (candidate[0] == 0 || candidate[5] == 0)
                    continue;
                for (unsigned transpose = 0; transpose < 2; ++transpose) {
                    bool match = true;
                    for (unsigned k = 0; k < 16; ++k) {
                        float ref = candidate[transpose ? (k % 4) * 4 + k / 4 : k];
                        if (!(std::abs(ref - src[i + k]) <= 0.00002f)) {
                            match = false;
                            break;
                        }
                    }
                    if (!match)
                        continue;
                    ++s.matrices;
                    if (++s.matches[{bytes, i * 4}] == 1 && s.matches.size() <= 100)
                        std::fprintf(logFile, " matrix bytes=%u offset=%llu camera=%x transpose=%u\n",
                                     bytes, i * 4, j * 4, transpose);
                }
            }
        }
        if (i + 16 <= end && std::abs(src[i] - s.mx) < 0.00001f &&
            std::abs(src[i + 5] - s.my) < 0.00001f && (src[i + 11] == 1 || src[i + 14] == 1) &&
            src[i + 15] == 0) {
            if (++s.cameras <= 16)
                std::fprintf(logFile, " projection call=%u root=%u offset=%llu bytes=%u\n", call, root,
                             i * 4, bytes);
        }
        if (s.xyz[0] != 0 && s.xyz[0] == src[i] && s.xyz[1] == src[i + 1] && s.xyz[2] == src[i + 2]) {
            if (++s.positions <= 16)
                std::fprintf(logFile, " position call=%u root=%u offset=%llu bytes=%u\n", call, root,
                             i * 4, bytes);
        }
    }
    if (s.cameras != projections || s.positions != positions || s.matrices != matrices)
        s.descriptors.matched[address] = {bytes, s.cameras - projections, s.matrices - matrices,
                                          s.positions - positions};
}

void(STDMETHODCALLTYPE *originalCopy)(ID3D12Device *, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE *,
                                      const UINT *, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE *,
                                      const UINT *, D3D12_DESCRIPTOR_HEAP_TYPE);
void STDMETHODCALLTYPE copy(ID3D12Device *device, UINT toCount, const D3D12_CPU_DESCRIPTOR_HANDLE *to,
                            const UINT *toSizes, UINT fromCount, const D3D12_CPU_DESCRIPTOR_HANDLE *from,
                            const UINT *fromSizes, D3D12_DESCRIPTOR_HEAP_TYPE type) {
    if (type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV && sampling.load(std::memory_order_relaxed)) {
        std::lock_guard lock(guard);
        for (UINT k = 0; k < toCount; k++)
            stats.descriptors.copiesTo[to[k].ptr] = toSizes ? toSizes[k] : 1;
        UINT i = 0, j = 0, x = 0, y = 0;
        while (i < toCount && j < fromCount) {
            UINT n = toSizes ? toSizes[i] : 1, m = fromSizes ? fromSizes[j] : 1;
            auto len = (std::min)(n - x, m - y);
            stats.descriptors.copy(to[i].ptr + UINT64(x) * stride, from[j].ptr + UINT64(y) * stride,
                                   len);
            x += len;
            y += len;
            if (x == n) {
                ++i;
                x = 0;
            }
            if (y == m) {
                ++j;
                y = 0;
            }
        }
    }
    if (pair.ready && type == Pair::type && pair.device.Get() == device) {
        UINT i = 0, j = 0, x = 0, y = 0;
        while (i < toCount && j < fromCount) {
            UINT n = toSizes ? toSizes[i] : 1, m = fromSizes ? fromSizes[j] : 1;
            auto len = (std::min)(n - x, m - y);
            pair.copy({to[i].ptr + UINT64(x) * pair.step}, {from[j].ptr + UINT64(y) * pair.step}, len);
            x += len;
            y += len;
            if (x == n) {
                ++i;
                x = 0;
            }
            if (y == m) {
                ++j;
                y = 0;
            }
        }
    }
    originalCopy(device, toCount, to, toSizes, fromCount, from, fromSizes, type);
}
void(STDMETHODCALLTYPE *originalSimple)(ID3D12Device *, UINT, D3D12_CPU_DESCRIPTOR_HANDLE,
                                        D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_DESCRIPTOR_HEAP_TYPE);
void STDMETHODCALLTYPE simple(ID3D12Device *device, UINT n, D3D12_CPU_DESCRIPTOR_HANDLE to,
                              D3D12_CPU_DESCRIPTOR_HANDLE from, D3D12_DESCRIPTOR_HEAP_TYPE type) {
    if (type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV && sampling.load(std::memory_order_relaxed)) {
        std::lock_guard lock(guard);
        stats.descriptors.copiesTo[to.ptr] = n;
        stats.descriptors.copy(to.ptr, from.ptr, n);
    }
    if (pair.ready && type == Pair::type && pair.device.Get() == device)
        pair.copy(to, from, n);
    originalSimple(device, n, to, from, type);
}

// Derive signatures from the SDK to keep forwarding ABI-correct.
template <unsigned Slot, auto Method> struct Counter;
template <unsigned Slot, class C, class R, class... Args, R (C::*Method)(Args...)>
struct Counter<Slot, Method> {
    static inline R(STDMETHODCALLTYPE *real)(C *, Args...);
    static R STDMETHODCALLTYPE count(C *self, Args... args) {
        if constexpr (Slot == 10 || Slot == 11 || Slot == 21 || Slot == 22 || Slot == 28 || Slot == 29 ||
                      Slot == 30 || Slot == 31 || Slot == 32 || Slot == 46 || Slot == 13 || Slot == 59) {
            if (pairMode && pair.ready) {
                if (Pair::inside)
                    return real(self, args...);
                if constexpr (Slot == 13 || Slot == 59) {
                    if (pair.draw<Slot>(self, real, args...))
                        return;
                } else
                    pair.record<Slot>(self, args...);
            }
        }
        if (sampling.load(std::memory_order_relaxed)) {
            std::lock_guard lock(guard);
            ++stats.commands[Slot];
            if constexpr (Slot == 10)
                stats.descriptors.recording.erase(self);
            if constexpr (Slot == 12 || Slot == 13 || Slot == 59)
                stats.descriptors.draw(self, Slot);
            if constexpr (Slot == 21) {
                auto [n, vps] = std::make_tuple(args...);
                stats.descriptors.recording[self].width =
                    n && vps && vps[0].Width > 0 && vps[0].Width <= 65536 ? UINT(vps[0].Width) : 0;
            }
            if constexpr (Slot == 28)
                stats.descriptors.setHeap(self, args...);
            if constexpr (Slot == 30)
                stats.descriptors.setSignature(self, args...);
            if constexpr (Slot == 31 || Slot == 32)
                stats.descriptors.bind(self, Slot, args...);
            if constexpr (Slot == 37 || Slot == 38) {
                auto [root, va] = std::make_tuple(args...);
                record(Slot, root, va, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
            }
        }
        return real(self, args...);
    }
    static void track(C *cl) { patch(cl, Slot, real, count); }
};

HRESULT(STDMETHODCALLTYPE *originalRoot)(ID3D12Device *, UINT, const void *, SIZE_T, REFIID, void **);
HRESULT STDMETHODCALLTYPE root(ID3D12Device *d, UINT node, const void *blob, SIZE_T bytes, REFIID iid,
                               void **out) {
    HRESULT hr = originalRoot(d, node, blob, bytes, iid, out);
    if (SUCCEEDED(hr) && out && *out && iid == __uuidof(ID3D12RootSignature))
        Layout::remember(static_cast<ID3D12RootSignature *>(*out), blob, bytes);
    return hr;
}

void(STDMETHODCALLTYPE *originalCbv)(ID3D12Device *, const D3D12_CONSTANT_BUFFER_VIEW_DESC *,
                                     D3D12_CPU_DESCRIPTOR_HANDLE);
void STDMETHODCALLTYPE cbv(ID3D12Device *device, const D3D12_CONSTANT_BUFFER_VIEW_DESC *desc,
                           D3D12_CPU_DESCRIPTOR_HANDLE dst) {
    if (eyeMode && desc && desc->BufferLocation && desc->SizeInBytes >= 768 &&
        desc->SizeInBytes <= 3072) {
        std::lock_guard lock(guard);
        auto &e = experiment;
        auto it = uploads.upper_bound(desc->BufferLocation);
        if (e.views.size() < 8192 && it != uploads.begin()) {
            --it;
            auto delta = desc->BufferLocation - it->first;
            if (delta < it->second.size && desc->SizeInBytes <= it->second.size - delta)
                e.views[desc->BufferLocation] = {desc->SizeInBytes, e.frame, it->second.generation};
        }
    }
    if (desc && sampling.load(std::memory_order_relaxed)) {
        std::lock_guard lock(guard);
        // Attribute pass-local camera blocks to the engine allocators.
        if (++stats.sizes[desc->SizeInBytes] <= 2 && desc->SizeInBytes >= 1024) {
            void *entries[18]{};
            auto count = CaptureStackBackTrace(1, 18, entries, nullptr);
            auto base = uintptr_t(GetModuleHandleW(nullptr));
            std::fprintf(logFile, " cbv bytes=%u callers=", desc->SizeInBytes);
            for (unsigned i = 0; i < count; ++i) {
                auto rva = uintptr_t(entries[i]) - base;
                if (rva < 0x2920000)
                    std::fprintf(logFile, " %x", unsigned(rva));
            }
            std::fprintf(logFile, "\n");
        }
        record(17, 0, desc->BufferLocation, desc->SizeInBytes, dst.ptr);
    }
    if (pair.ready && pair.device.Get() == device)
        pair.descriptor(desc, dst);
    originalCbv(device, desc, dst);
}

void(STDMETHODCALLTYPE *originalExecute)(ID3D12CommandQueue *, UINT, ID3D12CommandList *const *);
void STDMETHODCALLTYPE execute(ID3D12CommandQueue *queue, UINT count, ID3D12CommandList *const *lists) {
    if (sampling.load(std::memory_order_relaxed)) {
        std::lock_guard lock(guard);
        for (UINT i = 0; i < count; ++i) {
            auto t = lists[i]->GetType();
            if (static_cast<unsigned>(t) < 4)
                ++stats.queues[t];
        }
    }
    originalExecute(queue, count, lists);
}
void track(IUnknown *device) {
    static std::mutex once;
    std::lock_guard lock(once);
    if (tracked || !device)
        return;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Device> d;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> cl;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&queue))) ||
        FAILED(queue->GetDevice(IID_PPV_ARGS(&d))) ||
        FAILED(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
        FAILED(d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                    IID_PPV_ARGS(&cl))))
        return;
    cl->Close();
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = 4096;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<Resource> dummy;
    if (FAILED(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &desc,
                                          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                          IID_PPV_ARGS(&dummy))))
        return;
    logFile = std::fopen("firefly-replay.log", "w");
    if (!logFile)
        return;
    patch(queue.Get(), 10, originalExecute, execute);
    patch(dummy.Get(), 8, originalMap, map);
    patch(dummy.Get(), 9, originalUnmap, unmap);
    stride = d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    patch(d.Get(), 16, originalRoot, root);
    patch(d.Get(), 17, originalCbv, cbv);
    patch(d.Get(), 23, originalCopy, copy);
    patch(d.Get(), 24, originalSimple, simple);
#define COUNT(idx, name) Counter<idx, &List::name>::track(cl.Get())
    COUNT(9, Close);
    COUNT(10, Reset);
    COUNT(11, ClearState);
    COUNT(12, DrawInstanced);
    COUNT(13, DrawIndexedInstanced);
    COUNT(14, Dispatch);
    COUNT(15, CopyBufferRegion);
    COUNT(16, CopyTextureRegion);
    COUNT(17, CopyResource);
    COUNT(18, CopyTiles);
    COUNT(19, ResolveSubresource);
    COUNT(21, RSSetViewports);
    COUNT(22, RSSetScissorRects);
    COUNT(26, ResourceBarrier);
    COUNT(27, ExecuteBundle);
    COUNT(28, SetDescriptorHeaps);
    COUNT(29, SetComputeRootSignature);
    COUNT(30, SetGraphicsRootSignature);
    COUNT(31, SetComputeRootDescriptorTable);
    COUNT(32, SetGraphicsRootDescriptorTable);
    COUNT(33, SetComputeRoot32BitConstant);
    COUNT(34, SetGraphicsRoot32BitConstant);
    COUNT(35, SetComputeRoot32BitConstants);
    COUNT(36, SetGraphicsRoot32BitConstants);
    COUNT(37, SetComputeRootConstantBufferView);
    COUNT(38, SetGraphicsRootConstantBufferView);
    COUNT(39, SetComputeRootShaderResourceView);
    COUNT(40, SetGraphicsRootShaderResourceView);
    COUNT(41, SetComputeRootUnorderedAccessView);
    COUNT(42, SetGraphicsRootUnorderedAccessView);
    COUNT(46, OMSetRenderTargets);
    COUNT(47, ClearDepthStencilView);
    COUNT(48, ClearRenderTargetView);
    COUNT(49, ClearUnorderedAccessViewUint);
    COUNT(50, ClearUnorderedAccessViewFloat);
    COUNT(51, DiscardResource);
    COUNT(53, EndQuery);
    COUNT(54, ResolveQueryData);
    COUNT(55, SetPredication);
    COUNT(59, ExecuteIndirect);
#undef COUNT
    ComPtr<ID3D12GraphicsCommandList7> newer;
    if (SUCCEEDED(cl.As(&newer))) {
        Counter<68, &ID3D12GraphicsCommandList4::BeginRenderPass>::track(newer.Get());
        Counter<72, &ID3D12GraphicsCommandList4::BuildRaytracingAccelerationStructure>::track(
            newer.Get());
        Counter<76, &ID3D12GraphicsCommandList4::DispatchRays>::track(newer.Get());
        Counter<79, &ID3D12GraphicsCommandList6::DispatchMesh>::track(newer.Get());
        Counter<80, &ID3D12GraphicsCommandList7::Barrier>::track(newer.Get());
    }
    std::fprintf(logFile, "Direct recording census, ID3D12GraphicsCommandList7=%d\n", newer ? 1 : 0);
    std::fflush(logFile);
    tracked = true;
}

HRESULT(STDMETHODCALLTYPE *originalCreate)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *,
                                           IDXGISwapChain **);
HRESULT(STDMETHODCALLTYPE *originalCreateHwnd)(IDXGIFactory2 *, IUnknown *, HWND,
                                               const DXGI_SWAP_CHAIN_DESC1 *,
                                               const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *,
                                               IDXGISwapChain1 **);
HRESULT STDMETHODCALLTYPE create(IDXGIFactory *f, IUnknown *device, DXGI_SWAP_CHAIN_DESC *d,
                                 IDXGISwapChain **s) {
    HRESULT hr = originalCreate(f, device, d, s);
    if (SUCCEEDED(hr))
        track(device);
    return hr;
}
HRESULT STDMETHODCALLTYPE createHwnd(IDXGIFactory2 *f, IUnknown *device, HWND w,
                                     const DXGI_SWAP_CHAIN_DESC1 *d,
                                     const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fs, IDXGIOutput *monitor,
                                     IDXGISwapChain1 **s) {
    HRESULT hr = originalCreateHwnd(f, device, w, d, fs, monitor, s);
    if (SUCCEEDED(hr))
        track(device);
    return hr;
}
} // namespace

void enableEye(bool enabled) {
    eyeMode = true;
    pairMode = enabled;
}
namespace {
using Device = ID3D12Device;
using Cpu = D3D12_CPU_DESCRIPTOR_HANDLE;
void(STDMETHODCALLTYPE *originalSrv)(Device *, Resource *, const D3D12_SHADER_RESOURCE_VIEW_DESC *, Cpu);
void(STDMETHODCALLTYPE *originalUav)(Device *, Resource *, Resource *,
                                     const D3D12_UNORDERED_ACCESS_VIEW_DESC *, Cpu);
HRESULT(STDMETHODCALLTYPE *originalSignature)(Device *, const D3D12_COMMAND_SIGNATURE_DESC *,
                                              ID3D12RootSignature *, REFIID, void **);
void STDMETHODCALLTYPE srv(Device *dev, Resource *resource, const D3D12_SHADER_RESOURCE_VIEW_DESC *view,
                           Cpu dst) {
    if (pair.ready && dev == pair.device.Get()) {
        pair.clear(dst);
        if (pair.visible(dst))
            originalSrv(dev, resource, view, pair.twin(dst));
    }
    originalSrv(dev, resource, view, dst);
}
void STDMETHODCALLTYPE uav(Device *dev, Resource *resource, Resource *counter,
                           const D3D12_UNORDERED_ACCESS_VIEW_DESC *view, Cpu dst) {
    if (pair.ready && dev == pair.device.Get()) {
        pair.clear(dst);
        if (pair.visible(dst))
            originalUav(dev, resource, counter, view, pair.twin(dst));
    }
    originalUav(dev, resource, counter, view, dst);
}
HRESULT STDMETHODCALLTYPE signature(Device *dev, const D3D12_COMMAND_SIGNATURE_DESC *desc,
                                    ID3D12RootSignature *root, REFIID iid, void **out) {
    HRESULT hr = originalSignature(dev, desc, root, iid, out);
    if (SUCCEEDED(hr) && desc && desc->NumArgumentDescs && out && *out &&
        iid == __uuidof(ID3D12CommandSignature)) {
        auto last = desc->pArgumentDescs[desc->NumArgumentDescs - 1].Type;
        UINT draw = last == D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED ||
                    last == D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
        static_cast<ID3D12CommandSignature *>(*out)->SetPrivateData(Pair::drawKey, sizeof(draw), &draw);
    }
    return hr;
}
} // namespace
void mirror(void *heap) {
    if (!pairMode || !pair.start(static_cast<ID3D12DescriptorHeap *>(heap)))
        return;
    auto *dev = pair.device.Get();
    patch(dev, 16, originalRoot, root);
    patch(dev, 17, originalCbv, cbv);
    patch(dev, 18, originalSrv, srv);
    patch(dev, 19, originalUav, uav);
    patch(dev, 23, originalCopy, copy);
    patch(dev, 24, originalSimple, simple);
    patch(dev, 41, originalSignature, signature);
    pair.makeCbv = originalCbv;
    pair.copyRange = originalSimple;
    pair.ready =
        originalCbv && originalSrv && originalUav && originalCopy && originalSimple && originalSignature;
}

void placeEye(UINT64 frame, const void *camera, const void *shifted, const void *other, int mm) {
    if (!tracked || !eyeMode)
        return;
    std::lock_guard lock(guard);
    auto &e = experiment;
    if (e.frame && (e.frame % 30 == 0 || e.mm != mm)) {
        std::fprintf(logFile,
                     "eye frame=%llu mm=%d writers=%u candidates=%u matched=%u changed=%u mask=%x\n",
                     e.frame, e.mm, e.writes, unsigned(e.views.size()), e.matched, e.changes, e.mask);
        for (auto [k, n] : e.callers)
            std::fprintf(logFile, " writer caller=%x bytes=%u count=%u\n", k.first, k.second, n);
        std::fflush(logFile);
    }
    e.frame = frame;
    e.mm = mm;
    e.writes = e.matched = e.changes = e.mask = 0;
    e.callers.clear();
    std::erase_if(e.views, [&](const auto &kv) { return kv.second.frame + 1 < frame; });
    e.eye = {Transforms::read(camera), Transforms::read(shifted)};
    if (pairMode) {
        e.other = {e.eye.source, Transforms::read(other)};
        pair.report(logFile, frame, mm);
    }
}
void written(UINT64 gpu, void *cpu, unsigned caller) {
    if (!tracked || !eyeMode || !gpu || !cpu)
        return;
    std::lock_guard lock(guard);
    auto &e = experiment;
    ++e.writes;
    auto candidate = e.views.find(gpu);
    if (candidate == e.views.end())
        return;
    auto view = candidate->second;
    e.views.erase(candidate);
    auto it = uploads.upper_bound(gpu);
    if (it == uploads.begin())
        return;
    --it;
    auto delta = gpu - it->first;
    // Both independent engine translations must identify the same bytes
    // inside a currently mapped D3D12 resource. Exclude CBV alignment padding.
    if (it->second.generation != view.generation || delta >= it->second.size ||
        view.bytes > it->second.size - delta || static_cast<BYTE *>(it->second.data) + delta != cpu)
        return;
    ++e.matched;
    if (!e.mm)
        return;
    if (pairMode && (!pair.ready || !pair.write(gpu, cpu, e.other, view.bytes)))
        return;
    auto result = e.eye.patch(cpu, view.bytes - 255);
    if (result.count) {
        ++e.callers[{caller, view.bytes}];
        e.changes += result.count;
        e.mask |= result.mask;
    }
}

void observe(IUnknown *factory) {
    static std::mutex once;
    std::lock_guard lock(once);
    ComPtr<IDXGIFactory2> f;
    if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&f)))) {
        patch(f.Get(), 10, originalCreate, create);
        patch(f.Get(), 15, originalCreateHwnd, createHwnd);
    }
}

void frame(unsigned long long id, const void *camera, float x, float y, float z) {
    if (!tracked)
        return;
    std::lock_guard lock(guard);
    if (sampling.exchange(false)) {
        auto &s = stats;
        for (auto &candidate : s.pending)
            inspect(candidate);
        std::fprintf(logFile,
                     "frame=%llu direct=%u compute=%u copy=%u mappedBuffers=%zu sampled=%u mapped=%u "
                     "projections=%u positions=%u\n",
                     s.frame, s.queues[0], s.queues[2], s.queues[3], uploads.size(), s.samples, s.mapped,
                     s.cameras, s.positions);
        for (unsigned i = 0; i < 81; i++)
            if (s.commands[i])
                std::fprintf(logFile, " %u=%u", i, s.commands[i]);
        std::fputs("\n roots", logFile);
        for (auto [k, n] : s.roots)
            std::fprintf(logFile, " %u:%u=%u", k.first, k.second, n);
        std::fputs("\n sizes", logFile);
        for (auto [size, n] : s.sizes)
            std::fprintf(logFile, " %u=%u", size, n);
        std::fputs("\n", logFile);
        s.descriptors.report(logFile);
        std::fflush(logFile);
    }
    if (id % 180 == 90) {
        stats = Stats{};
        stats.frame = id;
        std::memcpy(stats.transforms.data(), camera, sizeof(stats.transforms));
        stats.mx = stats.transforms[32];
        stats.my = stats.transforms[37];
        stats.descriptors.step = stride;
        stats.xyz = {x, y, z};
        sampling = true;
    }
}
} // namespace replay
