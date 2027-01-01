#pragma once
#include "log.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <cmath>

namespace fg::metrics {
inline bool requested() {
    static const bool yes = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"FIREFLY_FG_METRICS", value, 2) == 1 && value[0] == L'1';
    }();
    return yes;
}

// Small patches across the frame. Retain no pictures or pixel values in
// logs. A nonzero delta confirms a generated frame differs from the real
// image. In smooth motion the delta should decrease toward the real frame.
struct Patches {
    static constexpr UINT width = 64, height = 8;
    static constexpr UINT pitch = width * sizeof(UINT);
    static constexpr UINT tile = pitch * height;
    static constexpr UINT bytes = 9 * tile;
    static_assert(pitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT == 0);
    static_assert(tile % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT == 0);
    Microsoft::WRL::ComPtr<ID3D12Resource> readback;
    UINT bits{}, count{};
    bool prepare(ID3D12Device* device, DXGI_FORMAT format, UINT n) {
        if (!readback) {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC buffer{};
            buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            buffer.Width = 6 * bytes;
            buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = buffer.SampleDesc.Count = 1;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                       D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)))) return false;
        }
        bits = format == DXGI_FORMAT_R10G10B10A2_UNORM ? 10 : 8;
        count = n;
        return true;
    }
    void sample(ID3D12GraphicsCommandList* list, ID3D12Resource* image, UINT index) {
        D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
        auto d = image->GetDesc();
        src.pResource = image;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.pResource = readback.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Footprint = {d.Format, width, height, 1, pitch};
        for (UINT i = 0; i < 9; ++i) {
            UINT x = UINT(d.Width) * (1 + i % 3) / 4 - width / 2;
            UINT y = d.Height * (1 + i / 3) / 4 - height / 2;
            D3D12_BOX box{x, y, 0, x + width, y + height, 1};
            dst.PlacedFootprint.Offset = index * bytes + i * tile;
            list->CopyTextureRegion(&dst, 0, 0, 0, &src, &box);
        }
    }
    void report() {
        if (!count) return;
        const UINT n = count;
        count = 0;
        UINT* pixels{};
        D3D12_RANGE range{0, (n + 1) * bytes};
        if (FAILED(readback->Map(0, &range, reinterpret_cast<void**>(&pixels)))) return;
        constexpr UINT length = bytes / sizeof(UINT);
        const UINT mask = (1u << bits) - 1;
        double differences[5]{};
        for (UINT frame = 1; frame <= n; ++frame) {
            UINT sum{};
            for (UINT i = 0; i < length; ++i) {
                UINT a = pixels[i], b = pixels[frame * length + i];
                for (UINT k = 0; k < 3; ++k) {
                    sum += std::abs(int(a & mask) - int(b & mask));
                    a >>= bits;
                    b >>= bits;
                }
            }
            differences[frame - 1] = sum * 255.0 / (length * 3 * mask);
        }
        D3D12_RANGE empty{};
        readback->Unmap(0, &empty);
        modLog(MOD_NAME " NGX patch delta count=%u meanAbsRGB8=[%.3f %.3f %.3f %.3f %.3f]", n,
               differences[0], differences[1], differences[2], differences[3], differences[4]);
    }
};
}
