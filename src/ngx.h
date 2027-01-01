#pragma once
#include <d3d12.h>
#include <cstdint>

namespace ngx {
// A borrowed NGX session. Never initialize a new one or shut the game's down.
struct Params {
    void* object{};
    // MSVC groups overloaded virtuals in reverse declaration order. MinGW
    // using the regular C++ declaration would call the wrong overload.
    template<class R, class T> R call(unsigned index, const char* key, T value) const {
        auto table = *static_cast<void***>(object);
        return reinterpret_cast<R(*)(void*, const char*, T)>(table[index])(object, key, value);
    }
    void ptr(const char* key, void* v) const { call<void>(0, key, v); }
    void resource(const char* key, ID3D12Resource* v) const { call<void>(1, key, v); }
    void integer(const char* key, int v) const { call<void>(3, key, v); }
    void number(const char* key, UINT v) const { call<void>(4, key, v); }
    void real(const char* key, float v) const { call<void>(6, key, v); }
    void serial(const char* key, UINT64 v) const { call<void>(7, key, v); }
    int available(const char* key) const {
        int v = 0;
        return call<UINT>(11, key, &v) == 1 ? v : 0;
    }
    UINT limit(const char* key) const {
        UINT v = 0;
        return call<UINT>(12, key, &v) == 1 ? v : 0;
    }
};

struct Api {
    UINT (*caps)(void**);
    UINT (*alloc)(void**);
    UINT (*destroy)(void*);
    UINT (*create)(ID3D12GraphicsCommandList*, UINT, void*, void**);
    UINT (*evaluate)(ID3D12GraphicsCommandList*, void*, void*, void*);
    UINT (*release)(void*);

    bool resolve() {
        auto module = GetModuleHandleW(L"_nvngx.dll");
        if (!module) return false;
        auto find = [module]<class T>(T& fn, const char* name) {
            fn = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module, name)));
            return fn != nullptr;
        };
        return find(caps, "NVSDK_NGX_D3D12_GetCapabilityParameters") &&
               find(alloc, "NVSDK_NGX_D3D12_AllocateParameters") &&
               find(destroy, "NVSDK_NGX_D3D12_DestroyParameters") &&
               find(create, "NVSDK_NGX_D3D12_CreateFeature") &&
               find(evaluate, "NVSDK_NGX_D3D12_EvaluateFeature") &&
               find(release, "NVSDK_NGX_D3D12_ReleaseFeature");
    }
};
}
