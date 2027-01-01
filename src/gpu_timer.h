#pragma once
#include <d3d12.h>
#include <wrl/client.h>

// Each slot is reused only after its fence has passed. Resolve on the same
// direct queue as inference, and never block the game to collect a timing.
struct GpuTimer {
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
