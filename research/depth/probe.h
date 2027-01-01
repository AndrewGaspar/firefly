// Lab-only event trace. No extra barriers, GPU copies or depth readbacks.
#pragma once
#include <atomic>
#include <cstdio>
#include <string>
#include <d3d12.h>
#include "log.h"

namespace depth_probe {
using List = ID3D12GraphicsCommandList;
using Resource = ID3D12Resource;
using Location = D3D12_TEXTURE_COPY_LOCATION;
struct Record {
    const char* event;
    const void* list;
    const void* resource;
    const void* peer;
    unsigned width, height, format, flags, before, after, plane;
};

inline std::atomic_bool armed;
inline SRWLOCK lock = SRWLOCK_INIT;
inline Record trace[32768]{};
inline unsigned used;

inline void append(const Record& r) {
    AcquireSRWLockExclusive(&lock);
    if (armed.load(std::memory_order_relaxed) && used < std::size(trace))
        trace[used++] = r;
    ReleaseSRWLockExclusive(&lock);
}

inline void event(const char* name, List* list, Resource* r, Resource* peer = nullptr,
                  unsigned before = 0, unsigned after = 0, UINT plane = 0) {
    if (!r) return;
    auto d = r->GetDesc();
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.Width < 400 ||
        d.Width < d.Height || !(d.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return;
    append({name, list, r, peer, UINT(d.Width), d.Height, UINT(d.Format), UINT(d.Flags),
            before, after, plane});
}

inline void (STDMETHODCALLTYPE *barriers)(List*, UINT, const D3D12_RESOURCE_BARRIER*);
inline void (STDMETHODCALLTYPE *region)(List*, const Location*, UINT, UINT, UINT,
                                       const Location*, const D3D12_BOX*);
inline void (STDMETHODCALLTYPE *whole)(List*, Resource*, Resource*);

inline void STDMETHODCALLTYPE observeBarriers(List* list, UINT count,
                                              const D3D12_RESOURCE_BARRIER* array) {
    if (armed.load(std::memory_order_relaxed)) {
        for (UINT i = 0; i < count; ++i) {
            const auto& b = array[i];
            if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) continue;
            const auto& t = b.Transition;
            event(b.Flags == D3D12_RESOURCE_BARRIER_FLAG_NONE ? "barrier" :
                  b.Flags == D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY ? "begin" : "end",
                  list, t.pResource, nullptr, t.StateBefore, t.StateAfter, t.Subresource);
        }
    }
    barriers(list, count, array);
}

inline void STDMETHODCALLTYPE observeRegion(List* list, const Location* dst, UINT x, UINT y, UINT z,
                                             const Location* src, const D3D12_BOX* box) {
    if (armed.load(std::memory_order_relaxed) && dst && src) {
        if (src->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX)
            event("read", list, src->pResource, dst->pResource, 0, 0, src->SubresourceIndex);
        if (dst->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX)
            event("write", list, dst->pResource, src->pResource, 0, 0, dst->SubresourceIndex);
    }
    region(list, dst, x, y, z, src, box);
}

inline void STDMETHODCALLTYPE observeCopy(List* list, Resource* dst, Resource* src) {
    if (armed.load(std::memory_order_relaxed)) {
        event("read", list, src, dst);
        event("write", list, dst, src);
    }
    whole(list, dst, src);
}

inline void submitted(ID3D12CommandQueue* q, UINT count, ID3D12CommandList* const* lists) {
    if (!armed.load(std::memory_order_relaxed)) return;
    for (UINT i = 0; i < count; ++i)
        append({"submit", lists[i], q, nullptr, 0, 0, 0, 0, 0, 0, 0});
}

template<class Fn>
bool watch(void** table, unsigned index, Fn& original, Fn hook) {
    auto** slot = &table[index];
    DWORD prior;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prior)) return false;
    auto* old = *slot;
    original = reinterpret_cast<Fn>(old);
    auto* replaced = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(hook), old);
    VirtualProtect(slot, sizeof(void*), prior, &prior);
    return old == replaced;
}

inline std::wstring install(List* list) {
    wchar_t dir[MAX_PATH]{}, value[2]{};
    UINT len = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", dir, MAX_PATH);
    if (!len || len >= MAX_PATH || !GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) ||
        GetEnvironmentVariableW(L"QUIVER_DEPTH_PROBE", value, 2) != 1 || value[0] != L'1')
        return {};
    auto** table = *reinterpret_cast<void***>(list);
    if (!watch(table, 26, barriers, observeBarriers) ||
        !watch(table, 16, region, observeRegion) ||
        !watch(table, 17, whole, observeCopy)) return {};
    modLog("Depth census installed. Touch depth.capture in the run directory to sample.");
    return std::wstring(dir) + L"/";
}

inline void save(const std::wstring& dir, unsigned id) {
    auto file = dir + L"depth-" + std::to_wstring(id) + L".tsv";
    FILE* out = _wfopen(file.c_str(), L"wb");
    if (!out) return;
    std::fprintf(out, "event\tlist\tresource\tpeer\tw\th\tformat\tflags\tbefore\tafter\tsubresource\n");
    for (unsigned i = 0; i < used; ++i) {
        const auto& r = trace[i];
        std::fprintf(out, "%s\t%p\t%p\t%p\t%u\t%u\t%u\t%x\t%x\t%x\t%x\n",
                     r.event, r.list, r.resource, r.peer, r.width, r.height, r.format, r.flags,
                     r.before, r.after, r.plane);
    }
    std::fclose(out);
    modLog("Depth census saved depth-%u.tsv events=%u capped=%d", id, used, int(used == std::size(trace)));
}

// Called from the serialized compositor, including flat HSBS without DLSS.
inline void arm(List* list) {
    static const auto dir = install(list);
    if (dir.empty()) return;
    static FILETIME previous{};
    static unsigned wait, frames, sample;
    if (frames) {
        append({"present", list, nullptr, nullptr, 0, 0, 0, 0, 0, 0, 0});
        if (--frames) return;
        AcquireSRWLockExclusive(&lock);
        armed.store(false);
        ReleaseSRWLockExclusive(&lock);
        save(dir, ++sample);
        return;
    }
    if (++wait % 16) return;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExW((dir + L"depth.capture").c_str(), GetFileExInfoStandard, &attr) ||
        !CompareFileTime(&attr.ftLastWriteTime, &previous)) return;
    previous = attr.ftLastWriteTime;
    frames = 4;
    AcquireSRWLockExclusive(&lock);
    used = 0;
    armed.store(true);
    ReleaseSRWLockExclusive(&lock);
}
}
