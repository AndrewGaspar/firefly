// Optional lab capture of the final displayed surface. Each readback
// follows the existing frame allocator fence, with no GPU waits added.
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <string>
#include "log.h"

namespace burst {
inline std::wstring directory() {
    wchar_t dir[MAX_PATH]{}, value[2]{};
    UINT n = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", dir, MAX_PATH);
    if (!n || n >= MAX_PATH || !GetEnvironmentVariableW(L"QUIVER_LAB", nullptr, 0) ||
        GetEnvironmentVariableW(L"QUIVER_PAIR_BURST", value, 2) != 1 || value[0] != L'1')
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
    left = 5;
    return true;
}
struct Shot {
    Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
    std::wstring name;
    DWORD bytes{};

    void save() {
        if (!buffer) return;
        void* data;
        if (SUCCEEDED(buffer->Map(0, nullptr, &data))) {
            HANDLE file = CreateFileW((directory() + name).c_str(), GENERIC_WRITE, FILE_SHARE_READ,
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
}
