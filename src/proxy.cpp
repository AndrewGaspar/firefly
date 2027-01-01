#include <windows.h>
#include <dxgi1_4.h>

#include <bit>
#include <cstring>
#include <cwchar>
#include <string>

#include "hooks.h"

namespace {
HMODULE self;
bool game;

HMODULE systemDxgi() {
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (!n || n >= MAX_PATH) return nullptr;
    auto lib = LoadLibraryW((std::wstring(path, n) + L"\\dxgi.dll").c_str());
    return lib == self ? nullptr : lib;
}

template<class T>
T forward(const char* name) {
    static HMODULE dxgi = systemDxgi();
    return dxgi ? std::bit_cast<T>(GetProcAddress(dxgi, name)) : nullptr;
}

HRESULT finish(HRESULT hr, void** out) {
    if (game && SUCCEEDED(hr) && out && *out) {
        hooks::initialize();
        hooks::factory(static_cast<IUnknown*>(*out));
    }
    return hr;
}
}

extern "C" HRESULT WINAPI CreateDXGIFactory(REFIID id, void** out) {
    static auto fn = forward<decltype(&CreateDXGIFactory)>("CreateDXGIFactory");
    return fn ? finish(fn(id, out), out) : E_FAIL;
}
extern "C" HRESULT WINAPI CreateDXGIFactory1(REFIID id, void** out) {
    static auto fn = forward<decltype(&CreateDXGIFactory1)>("CreateDXGIFactory1");
    return fn ? finish(fn(id, out), out) : E_FAIL;
}
extern "C" HRESULT WINAPI CreateDXGIFactory2(UINT flags, REFIID id, void** out) {
    static auto fn = forward<decltype(&CreateDXGIFactory2)>("CreateDXGIFactory2");
    return fn ? finish(fn(flags, id, out), out) : E_FAIL;
}
extern "C" HRESULT WINAPI DXGIDeclareAdapterRemovalSupport() {
    static auto fn = forward<decltype(&DXGIDeclareAdapterRemovalSupport)>("DXGIDeclareAdapterRemovalSupport");
    return fn ? fn() : S_OK;
}
extern "C" HRESULT WINAPI DXGIGetDebugInterface1(UINT flags, REFIID id, void** out) {
    static auto fn = forward<decltype(&DXGIGetDebugInterface1)>("DXGIGetDebugInterface1");
    return fn ? fn(flags, id, out) : E_NOINTERFACE;
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    self = module;
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return TRUE;
    auto base = std::wcsrchr(path, L'\\');
    const auto* name = base ? base + 1 : path;
    const bool first = std::strcmp(MOD_ID, "firefly") == 0;
    game = !_wcsicmp(name, first ? L"tlou-i.exe" : L"tlou-ii.exe") ||
           !_wcsicmp(name, first ? L"tlou-i-l.exe" : L"tlou-ii-l.exe");
    if (game) hooks::attach();
    return TRUE;
}
