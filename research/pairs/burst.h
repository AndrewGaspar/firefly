// Optional lab capture of the final displayed surface. Each readback
// follows the existing frame allocator fence, with no GPU waits added.
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <string>
#include "log.h"

namespace burst {
// Sequence proof for the final Vulkan presenter. Write after all generation
// and packing so synthetic images never inherit blended source tags.
inline void stamp(ID3D12GraphicsCommandList* list, D3D12_CPU_DESCRIPTOR_HANDLE target,
                  UINT width, UINT height, UINT64 pair, bool swap, unsigned interpolation) {
    static const bool enabled = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) &&
               GetEnvironmentVariableW(L"QUIVER_PAIR_TAG", value, 2) == 1 && value[0] == L'1';
    }();
    if (!enabled || width < 32 || !height) return;
    D3D12_RECT rect[2][32]{};
    UINT count[2]{};
    for (UINT i = 0; i < 2; ++i) {
        const UINT tag = 0xa000u | ((interpolation & 7u) << 9u) |
                         ((i ^ UINT(swap)) << 8u) | (UINT(pair) & 255u);
        for (UINT bit = 0; bit < 16; ++bit) {
            const LONG x = LONG(i * (width / 2) + bit);
            const UINT value = (tag >> bit) & 1;
            rect[value][count[value]++] = {x, LONG(height - 1), x + 1, LONG(height)};
        }
    }
    constexpr float colours[2][4]{{0, 0, 0, 1}, {1, 1, 1, 1}};
    for (UINT i = 0; i < 2; ++i)
        list->ClearRenderTargetView(target, colours[i], count[i], rect[i]);
}

inline std::wstring directory(const wchar_t* option = L"QUIVER_PAIR_BURST") {
    wchar_t dir[MAX_PATH]{}, value[2]{};
    UINT n = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", dir, MAX_PATH);
    if (!n || n >= MAX_PATH || !GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) ||
        GetEnvironmentVariableW(option, value, 2) != 1 || value[0] != L'1')
        return {};
    return std::wstring(dir) + L"/";
}
inline bool requested(UINT64 serial) {
    static const auto dir = directory();
    static unsigned left;
    static FILETIME last{};
    if (dir.empty()) return false;
    if (left) {
        --left;
        return true;
    }
    if (serial % 16) return false;
    WIN32_FILE_ATTRIBUTE_DATA file{};
    if (!GetFileAttributesExW((dir + L"pair.capture").c_str(), GetFileExInfoStandard, &file) ||
        !CompareFileTime(&last, &file.ftLastWriteTime)) return false;
    last = file.ftLastWriteTime;
    left = 9;
    return true;
}
struct Shot {
    Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
    std::wstring name;
    DWORD bytes{};

    void save(const wchar_t* option = L"QUIVER_PAIR_BURST") {
        if (!buffer) return;
        const auto dir = directory(option);
        if (dir.empty()) { buffer.Reset(); return; }
        void* data;
        if (SUCCEEDED(buffer->Map(0, nullptr, &data))) {
            HANDLE file = CreateFileW((dir + name).c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                      nullptr, CREATE_ALWAYS, 0, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                DWORD written{};
                WriteFile(file, data, bytes, &written, nullptr);
                CloseHandle(file);
                modLog("stereo burst %ls bytes=%lu", name.c_str(), written);
            }
            D3D12_RANGE none{};
            buffer->Unmap(0, &none);
        }
        buffer.Reset();
    }
    void record(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                ID3D12Resource* back, UINT64 serial) {
        const auto d = back->GetDesc();
        D3D12_TEXTURE_COPY_LOCATION from{}, to{};
        UINT64 size{};
        device->GetCopyableFootprints(&d, 0, 1, 0, &to.PlacedFootprint, nullptr, nullptr, &size);
        if (!size || size > 128 * 1024 * 1024) return;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = bytes = DWORD(size);
        rd.Height = rd.DepthOrArraySize = rd.MipLevels = rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd,
                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer)))) return;
        name = L"pair-" + std::to_wstring(serial) + L"-" + std::to_wstring(d.Width) +
            L"-" + std::to_wstring(d.Height) + L"-" + std::to_wstring(d.Format) + L".raw";
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.pResource = buffer.Get();
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        from.pResource = back;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    }
};

#ifdef LOCAL_DLSSNR
inline constexpr auto comparisonOption = L"QUIVER_NEURAL_AB";
inline bool compareRequested() {
    static const auto dir = directory(comparisonOption);
    static unsigned interval{};
    static FILETIME last{};
    if (dir.empty() || (interval++ % 16)) return false;
    WIN32_FILE_ATTRIBUTE_DATA file{};
    if (!GetFileAttributesExW((dir + L"neural.capture").c_str(), GetFileExInfoStandard, &file) ||
        !CompareFileTime(&last, &file.ftLastWriteTime)) return false;
    last = file.ftLastWriteTime;
    return true;
}

struct Comparison {
    Shot images[4];
    Microsoft::WRL::ComPtr<ID3D12Resource> valid;

    void save() {
        if (valid) {
            void* data{};
            bool fresh = false;
            if (SUCCEEDED(valid->Map(0, nullptr, &data))) {
                fresh = *static_cast<UINT*>(data) == 1;
                D3D12_RANGE none{};
                valid->Unmap(0, &none);
            }
            if (!fresh) images[3].buffer.Reset();
            valid.Reset();
        }
        for (auto& image : images) image.save(comparisonOption);
    }
};
#endif
}
