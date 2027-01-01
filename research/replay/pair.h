#pragma once
// Geometry-only lab experiment. Record a second draw to the other half
// of a scene viewport. The command allocator, barriers, resources, simulation,
// culling and history updates stay on the original path.
#include "eyes.h"
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <d3d12.h>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <wrl/client.h>

namespace replay {
struct Pair {
    using Device = ID3D12Device;
    using Heap = ID3D12DescriptorHeap;
    using List = ID3D12GraphicsCommandList;
    using Cpu = D3D12_CPU_DESCRIPTOR_HANDLE;
    using Gpu = D3D12_GPU_DESCRIPTOR_HANDLE;
    using Cbv = D3D12_CONSTANT_BUFFER_VIEW_DESC;
    using Resource = ID3D12Resource;
    static constexpr auto type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    static constexpr UINT bytes = 2816;
    static constexpr UINT capacity = 32768;
    static constexpr GUID drawKey{
        0xb48f1896, 0x7509, 0x41de, {0xb9, 0x3c, 0x38, 0xbc, 0x70, 0xa4, 0xa7, 0xb1}};
    static inline thread_local bool inside;
    std::atomic<bool> ready{}, active{};
    Microsoft::WRL::ComPtr<Device> device;
    // The retail allocator at 0x1ee40ba creates three shader-visible
    // heaps. The app can rotate to another heap on every recording.
    struct Bank {
        Microsoft::WRL::ComPtr<Heap> source, other;
        UINT64 cpuBase{}, cpuCopy{}, gpuBase{}, gpuCopy{};
    };
    std::array<Bank, 3> banks;
    unsigned bankCount{};
    Microsoft::WRL::ComPtr<Resource> upload;
    BYTE *mapped{};
    UINT64 uploadGpu{}, span{};
    UINT step{};
    std::mutex dataLock;
    std::map<UINT64, UINT64> staging;
    std::unordered_map<UINT64, UINT> slots;
    std::unordered_map<UINT64, UINT64> shifted;
    std::map<UINT64, UINT64> waiting;
    struct Counts {
        unsigned copies{}, swaps{}, writes{}, direct{}, indirect{}, unsupported{}, eligible{},
            attempts{}, scene{}, sceneDepth{}, sceneHeap{};
    };
    Counts counts;
    void(STDMETHODCALLTYPE *makeCbv)(Device *, const Cbv *, Cpu){};
    void(STDMETHODCALLTYPE *copyRange)(Device *, UINT, Cpu, Cpu, D3D12_DESCRIPTOR_HEAP_TYPE){};
    bool start(Heap *heap) {
        if (!heap || ready || bankCount == banks.size())
            return false;
        auto d = heap->GetDesc();
        if (d.Type != type || d.NumDescriptors != 786432 ||
            !(d.Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE))
            return false;
        auto &bank = banks[bankCount];
        if ((!device && FAILED(heap->GetDevice(IID_PPV_ARGS(&device)))) ||
            FAILED(device->CreateDescriptorHeap(&d, IID_PPV_ARGS(&bank.other))))
            return false;
        step = device->GetDescriptorHandleIncrementSize(type);
        bank.source = heap;
        bank.cpuBase = heap->GetCPUDescriptorHandleForHeapStart().ptr;
        bank.gpuBase = heap->GetGPUDescriptorHandleForHeapStart().ptr;
        bank.cpuCopy = bank.other->GetCPUDescriptorHandleForHeapStart().ptr;
        bank.gpuCopy = bank.other->GetGPUDescriptorHandleForHeapStart().ptr;
        span = UINT64(step) * d.NumDescriptors;
        if (!bank.cpuBase || !bank.gpuBase || !bank.cpuCopy || !bank.gpuCopy || !step)
            return false;
        if (++bankCount != banks.size())
            return false;
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = UINT64(capacity) * bytes;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_RANGE empty{};
        if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&upload))) ||
            FAILED(upload->Map(0, &empty, reinterpret_cast<void **>(&mapped))))
            return false;
        uploadGpu = upload->GetGPUVirtualAddress();
        return mapped && uploadGpu;
    }
    const Bank *find(Cpu c) const {
        for (auto &bank : banks)
            if (c.ptr - bank.cpuBase < span)
                return &bank;
        return nullptr;
    }
    bool visible(Cpu c) const { return find(c) != nullptr; }
    Cpu twin(Cpu c) const {
        auto *bank = find(c);
        return bank ? Cpu{bank->cpuCopy + (c.ptr - bank->cpuBase)} : Cpu{};
    }
    void descriptor(const Cbv *view, Cpu dst) {
        std::lock_guard lock(dataLock);
        waiting.erase(dst.ptr);
        if (view && view->BufferLocation && view->SizeInBytes == bytes) {
            staging[dst.ptr] = view->BufferLocation;
            shifted.erase(view->BufferLocation);
            if (visible(dst))
                waiting[dst.ptr] = view->BufferLocation;
        } else
            staging.erase(dst.ptr);
        if (visible(dst))
            makeCbv(device.Get(), view, twin(dst));
    }
    void clear(Cpu dst) {
        std::lock_guard lock(dataLock);
        staging.erase(dst.ptr);
        waiting.erase(dst.ptr);
    }
    // Every source virtual address has a stable partner. Never recycle an
    // offset for another address, even if recording spans several frames.
    bool write(UINT64 src, const void *cpu, const Eye &eye, unsigned size) {
        if (size != bytes)
            return false;
        std::lock_guard lock(dataLock);
        auto it = slots.find(src);
        if (it == slots.end()) {
            if (slots.size() == capacity)
                return false;
            it = slots.emplace(src, unsigned(slots.size())).first;
        }
        auto offset = UINT64(it->second) * bytes;
        auto *data = mapped + offset;
        std::memcpy(data, cpu, bytes);
        if (!eye.patch(data, bytes - 255).count)
            return false;
        shifted[src] = uploadGpu + offset;
        for (auto pending = waiting.begin(); pending != waiting.end();) {
            if (pending->second != src) {
                ++pending;
                continue;
            }
            Cbv view{uploadGpu + offset, bytes};
            makeCbv(device.Get(), &view, twin({pending->first}));
            ++counts.swaps;
            pending = waiting.erase(pending);
        }
        ++counts.writes;
        return true;
    }
    void copy(Cpu to, Cpu from, UINT n) {
        if (!n)
            return;
        std::lock_guard lock(dataLock);
        auto len = UINT64(n) * step;
        auto end = from.ptr + len;
        auto *direct = find(to);
        if (direct) {
            if (len > span - (to.ptr - direct->cpuBase))
                return;
            waiting.erase(waiting.lower_bound(to.ptr), waiting.lower_bound(to.ptr + len));
            copyRange(device.Get(), n, twin(to), from, type);
            counts.copies += n;
        } else {
            staging.erase(staging.lower_bound(to.ptr), staging.lower_bound(to.ptr + len));
        }
        for (auto it = staging.lower_bound(from.ptr); it != staging.end() && it->first < end; ++it) {
            Cpu dst{to.ptr + (it->first - from.ptr)};
            if (!direct) {
                staging[dst.ptr] = it->second;
                continue;
            }
            auto right = shifted.find(it->second);
            if (right == shifted.end()) {
                waiting[dst.ptr] = it->second;
                continue;
            }
            Cbv view{right->second, bytes};
            makeCbv(device.Get(), &view, twin(dst));
            ++counts.swaps;
        }
    }

    struct Tables {
        ID3D12RootSignature *signature{};
        std::array<Gpu, 32> handles{};
    };
    struct State {
        std::array<Heap *, 2> heaps{};
        unsigned num{}, index{2};
        const Bank *bank{};
        Tables graphics, compute;
        D3D12_VIEWPORT viewport{};
        D3D12_RECT scissor{};
        bool depth{}, overflow{};
        void setHeaps(UINT n, Heap *const *h, const std::array<Bank, 3> &banks) {
            if (n > 2) {
                overflow = true;
                return;
            }
            bool change = n != num;
            index = 2;
            num = n;
            for (unsigned i = 0; i < n; i++) {
                for (auto &candidate : banks)
                    if (h[i] == candidate.source.Get()) {
                        index = i;
                        bank = &candidate;
                    }
                if (h[i] != heaps[i])
                    change = true;
                heaps[i] = h[i];
            }
            if (change) {
                graphics.handles = {};
                compute.handles = {};
            }
        }
    };
    std::mutex listsLock;
    std::unordered_map<List *, State> lists;
    template <unsigned slot, class... Args> void record(List *cl, Args... args) {
        std::lock_guard lock(listsLock);
        auto &s = lists[cl];
        auto a = std::make_tuple(args...);
        if constexpr (slot == 10 || slot == 11)
            s = State{};
        if constexpr (slot == 21)
            s.viewport = std::get<0>(a) == 1 ? *std::get<1>(a) : D3D12_VIEWPORT{};
        if constexpr (slot == 22)
            s.scissor = std::get<0>(a) == 1 ? *std::get<1>(a) : D3D12_RECT{};
        if constexpr (slot == 28)
            s.setHeaps(args..., banks);
        if constexpr (slot == 29 || slot == 30) {
            auto &t = slot == 29 ? s.compute : s.graphics;
            if (t.signature != std::get<0>(a)) {
                t.signature = std::get<0>(a);
                t.handles = {};
            }
        }
        if constexpr (slot == 31 || slot == 32) {
            auto &t = slot == 31 ? s.compute : s.graphics;
            auto root = std::get<0>(a);
            if (root < t.handles.size())
                t.handles[root] = std::get<1>(a);
            else
                s.overflow = true;
        }
        if constexpr (slot == 46)
            s.depth = std::get<3>(a) != nullptr;
    }
    void bind(List *cl, const State &s, bool right) {
        auto heaps = s.heaps;
        if (right)
            heaps[s.index] = s.bank->other.Get();
        cl->SetDescriptorHeaps(s.num, heaps.data());
        for (unsigned i = 0; i < s.graphics.handles.size(); i++) {
            auto desc = s.graphics.handles[i];
            if (desc.ptr) {
                if (right && desc.ptr - s.bank->gpuBase < span)
                    desc.ptr = s.bank->gpuCopy + (desc.ptr - s.bank->gpuBase);
                cl->SetGraphicsRootDescriptorTable(i, desc);
            }
            if (!right && s.compute.handles[i].ptr)
                cl->SetComputeRootDescriptorTable(i, s.compute.handles[i]);
        }
    }
    template <unsigned slot, class R, class... Args> bool draw(List *cl, R real, Args... args) {
        if (!active.load(std::memory_order_relaxed))
            return false;
        State s;
        {
            std::lock_guard lock(listsLock);
            ++counts.attempts;
            auto it = lists.find(cl);
            if (it == lists.end())
                return false;
            s = it->second;
            auto &v = s.viewport;
            if (v.TopLeftX != 0 || v.TopLeftY != 0 || v.Width < 640 || v.Width > 1280 ||
                std::abs(v.Width - v.Height * 16.f / 9.f) > 8)
                return false;
            ++counts.scene;
            if (!s.depth)
                return false;
            ++counts.sceneDepth;
            if (s.overflow || s.index == 2)
                return false;
            ++counts.sceneHeap;
            if (s.scissor.left > 0 || s.scissor.right < v.Width || !s.graphics.signature)
                return false;
            ++counts.eligible;
            if constexpr (slot == 59) {
                auto signature = std::get<0>(std::make_tuple(args...));
                UINT yes{}, size = sizeof(yes);
                if (FAILED(signature->GetPrivateData(drawKey, &size, &yes)) || !yes) {
                    ++counts.unsupported;
                    return false;
                }
                ++counts.indirect;
            } else
                ++counts.direct;
        }
        inside = true;
        auto v = s.viewport;
        auto clip = s.scissor;
        v.Width *= 0.5f;
        clip.right = LONG(v.Width);
        cl->RSSetViewports(1, &v);
        cl->RSSetScissorRects(1, &clip);
        real(cl, args...);
        bind(cl, s, true);
        v.TopLeftX = v.Width;
        clip.left = LONG(v.Width);
        clip.right = s.scissor.right;
        cl->RSSetViewports(1, &v);
        cl->RSSetScissorRects(1, &clip);
        real(cl, args...);
        bind(cl, s, false);
        cl->RSSetViewports(1, &s.viewport);
        cl->RSSetScissorRects(1, &s.scissor);
        inside = false;
        return true;
    }
    void report(FILE *log, UINT64 frame, int mm) {
        std::scoped_lock lock(dataLock, listsLock);
        if (frame % 31 == 0) {
            std::fprintf(
                log,
                "pair frame=%llu ready=%u mm=%d slots=%zu copies=%u writes=%u swaps=%u "
                "draws=%u eligible=%u direct=%u indirect=%u unsupported=%u scene=%u depth=%u bound=%u\n",
                frame, unsigned(ready.load()), mm, slots.size(), counts.copies, counts.writes,
                counts.swaps, counts.attempts, counts.eligible, counts.direct, counts.indirect,
                counts.unsupported, counts.scene, counts.sceneDepth, counts.sceneHeap);
            std::fflush(log);
        }
        // Wait for one complete interval with confirmed camera descriptor
        // substitutions before binding the clone for any draw.
        active = ready && mm != 0 && counts.writes && counts.swaps && counts.copies;
        waiting.clear();
        counts = {};
    }
};
} // namespace replay
