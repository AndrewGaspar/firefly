#pragma once
#include <d3d12.h>
#include <array>
#include <cstdio>
#include <map>
#include <tuple>
#include <set>
#include <vector>
#include "roots.h"

namespace replay {
struct Descriptors {
    using Cpu = UINT64;
    struct Heap {
        UINT64 cpu{}, gpu{}, size{};
    };
    struct State {
        Heap heap;
        ID3D12RootSignature *signature{};
        Layout layout{};
        UINT width{};
        std::array<Cpu, 16> tables{};
    };
    struct Binding {
        unsigned cmd;
        Cpu start;
        unsigned root;
        unsigned width;
        bool known;
        unsigned mask;
    };
    // CBV index within a table is a hypothesis until confirmed from the
    // root signature. Log offsets in descriptors, never CPU/GPU addresses.
    struct Match {
        unsigned bytes, projections, matrices, positions;
    };
    unsigned step{}, copies{};
    std::map<Cpu, UINT64> views;
    std::map<UINT64, Match> matched;
    std::map<Cpu, unsigned> copiesTo;
    std::set<unsigned> sizes;
    std::map<ID3D12GraphicsCommandList *, State> recording;
    std::vector<Binding> binds;
    void setHeap(ID3D12GraphicsCommandList *cl, UINT count, ID3D12DescriptorHeap *const *heaps) {
        auto &s = recording[cl];
        auto previous = s.heap.gpu;
        s.heap = {};
        for (UINT i = 0; i < count; i++) {
            auto desc = heaps[i]->GetDesc();
            if (desc.Type != D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)
                continue;
            sizes.insert(desc.NumDescriptors);
            s.heap = {heaps[i]->GetCPUDescriptorHandleForHeapStart().ptr,
                      heaps[i]->GetGPUDescriptorHandleForHeapStart().ptr,
                      UINT64(desc.NumDescriptors) * step};
        }
        if (previous != s.heap.gpu)
            s.tables = {};
    }
    void setSignature(ID3D12GraphicsCommandList *cl, ID3D12RootSignature *signature) {
        auto &s = recording[cl];
        if (s.signature != signature) {
            s.tables = {};
            s.layout = Layout::get(signature);
        }
        s.signature = signature;
    }
    void bind(ID3D12GraphicsCommandList *cl, unsigned cmd, UINT root,
              D3D12_GPU_DESCRIPTOR_HANDLE handle) {
        auto &s = recording[cl];
        if (root >= s.tables.size())
            return;
        auto offset = handle.ptr - s.heap.gpu;
        auto cpu = offset < s.heap.size ? s.heap.cpu + offset : 0;
        if (cmd == 32)
            s.tables[root] = cpu;
        if (cpu)
            binds.push_back({cmd, cpu, root, s.width, cmd == 32 && s.layout.known, s.layout.cbvs[root]});
    }
    void draw(ID3D12GraphicsCommandList *cl, unsigned cmd) {
        auto &s = recording[cl];
        for (unsigned root = 0; root < s.tables.size(); ++root)
            if (s.tables[root])
                binds.push_back(
                    {cmd, s.tables[root], root, s.width, s.layout.known, s.layout.cbvs[root]});
    }
    void copy(Cpu to, Cpu from, UINT count) {
        if (!step || !count)
            return;
        auto end = from + UINT64(count) * step;
        views.erase(views.lower_bound(to), views.lower_bound(to + UINT64(count) * step));
        for (auto i = views.lower_bound(from); i != views.end() && i->first < end; ++i) {
            views[to + (i->first - from)] = i->second;
            ++copies;
        }
    }
    void report(FILE *f) {
        if (!step)
            return;
        using Key = std::tuple<unsigned, unsigned, unsigned, unsigned, unsigned, unsigned>;
        std::map<Key, unsigned> totals;
        unsigned known = 0;
        for (auto &b : binds) {
            if (b.known)
                ++known;
            auto span = copiesTo[b.start];
            auto end = b.start + UINT64(b.known ? 32u : span ? (std::min)(32u, span) : 1u) * step;
            for (auto it = views.lower_bound(b.start); it != views.end() && it->first < end; ++it) {
                auto hit = matched.find(it->second);
                if (hit == matched.end())
                    continue;
                auto delta = it->first - b.start;
                if (b.known && !(b.mask & (1u << (delta / step))))
                    continue;
                ++totals[{b.cmd, b.root, unsigned(delta / step), hit->second.bytes, b.width, span}];
            }
        }
        std::fprintf(f, " observedDescriptors=%zu copies=%u observedBinds=%zu stride=%u\n", views.size(),
                     copies, binds.size(), step);
        std::fprintf(f, " knownGraphics=%u\n", known);
        std::fprintf(f, " heaps");
        for (unsigned n : sizes)
            std::fprintf(f, " %u", n);
        std::fprintf(f, "\n");
        for (auto [key, count] : totals) {
            auto [cmd, root, offset, bytes, width, span] = key;
            std::fprintf(f, " table cmd=%u root=%u slot=%u bytes=%u width=%u count=%u span=%u\n", cmd,
                         root, offset, bytes, width, count, span);
        }
    }
};
} // namespace replay
