#pragma once
#include "ngx.h"
#include <wrl/client.h>
#include <string>

// Optional, lab-only NGX neural rendering experiment. Parameter names follow
// NVIDIA RTX Remix and the Pharos feature-18 experiment. Supply only images
// and game camera data. No application IDs or NGX initialization here.
namespace neural {
constexpr UINT feature = 18;

inline void configure(const ngx::Params& p, UINT width, UINT height) {
    p.number("DLSSNR.Width", width);
    p.number("DLSSNR.Height", height);
    p.integer("DLSSNR.Hint.Render.Preset", 2);
    p.integer("DLSSNR.Enabled", 1);
    p.integer("FreeMemOnReleaseFeature", 1);
}

inline void image(const ngx::Params& p, const char* name, ID3D12Resource* resource, UINT width, UINT height) {
    const std::string key(name);
    p.resource(name, resource);
    p.number((key + "SubrectBaseX").c_str(), 0);
    p.number((key + "SubrectBaseY").c_str(), 0);
    p.number((key + "SubrectWidth").c_str(), width);
    p.number((key + "SubrectHeight").c_str(), height);
}

inline void parameters(const ngx::Params& p, UINT width, UINT height, UINT rw, UINT rh,
                       ID3D12Resource* color, ID3D12Resource* output, ID3D12Resource* depth,
                       ID3D12Resource* motion, const float* scale, const float* jitter, bool inverted, bool reset) {
    image(p, "DLSSNR.Color", color, width, height);
    image(p, "DLSSNR.Output", output, width, height);
    image(p, "DLSSNR.Depth", depth, rw, rh);
    image(p, "DLSSNR.MVec", motion, rw, rh);
    p.resource("DLSSNR.ControlMask", nullptr);
    p.number("DLSSNR.Width", width);
    p.number("DLSSNR.Height", height);
    p.real("DLSSNR.MVecScaleX", rw * scale[0]);
    p.real("DLSSNR.MVecScaleY", rh * scale[1]);
    p.real("Jitter.Offset.X", jitter[0]);
    p.real("Jitter.Offset.Y", jitter[1]);
    p.integer("DLSSNR.DepthInverted", inverted);
    p.integer("DLSSNR.Reset", reset);
    p.integer("DLSSNR.Enabled", 1);
    p.integer("DLSSNR.UICorrection", 0);
    p.real("DLSSNR.Intensity", 1.0f);
    p.real("DLSSNR.LocalToneStrength", 0.3f);
    p.real("DLSSNR.LocalStructureStrength", 0.7f);
    p.number("DLSSNR.Style", 0);
    p.integer("DLSSNR.UseAutoMask", 1);
    p.integer("DLSSNR.MaskBlendMode", 2);
    p.real("DLSSNR.SkinStructureStrength", 0.5f);
}

// Each slot is reused only after its fence has passed. Resolve on the same
// direct queue as inference, and never block the game to collect a timing.
struct Timer {
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> queries;
    Microsoft::WRL::ComPtr<ID3D12Resource> readback;
    UINT64 frequency{};
    bool ready{};
    bool init(ID3D12Device* device, ID3D12CommandQueue* queue) {
        if (readback) return true;
        D3D12_QUERY_HEAP_DESC desc{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2, 0};
        if (FAILED(queue->GetTimestampFrequency(&frequency)) || !frequency ||
            FAILED(device->CreateQueryHeap(&desc, IID_PPV_ARGS(&queries)))) return false;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        buffer.Width = 2 * sizeof(UINT64);
        buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = buffer.SampleDesc.Count = 1;
        return SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                         D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)));
    }
    void start(ID3D12GraphicsCommandList* list) {
        list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
    }
    void stop(ID3D12GraphicsCommandList* list) {
        list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        list->ResolveQueryData(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, readback.Get(), 0);
        ready = true;
    }
    double milliseconds() {
        if (!ready) return -1;
        ready = false;
        UINT64* data{};
        D3D12_RANGE range{0, 2 * sizeof(UINT64)};
        if (FAILED(readback->Map(0, &range, reinterpret_cast<void**>(&data)))) return -1;
        auto elapsed = data[1] - data[0];
        D3D12_RANGE empty{};
        readback->Unmap(0, &empty);
        return 1000. * elapsed / frequency;
    }
};
}
