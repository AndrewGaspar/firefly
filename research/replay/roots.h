#pragma once
#include <array>
#include <bit>
#include <d3d12.h>
#include <wrl/client.h>
namespace replay {
// Keep CBV slot masks only. Descriptor tables for samplers, textures and
// unbounded bindless ranges need different replay strategies.
struct Layout {
    static constexpr GUID id{
        0xb2bf7153, 0x0029, 0x442a, {0x87, 0x91, 0x77, 0xd8, 0x3e, 0x61, 0x8a, 0x71}};
    std::array<unsigned, 16> cbvs{};
    unsigned flags{};
    bool known{};
    static Layout get(ID3D12RootSignature *root) {
        Layout l;
        UINT bytes = sizeof(l);
        if (root && SUCCEEDED(root->GetPrivateData(id, &bytes, &l)) && bytes == sizeof(l))
            return l;
        return {};
    }
    static void remember(ID3D12RootSignature *root, const void *blob, SIZE_T bytes) {
        using Fn = decltype(&D3D12CreateVersionedRootSignatureDeserializer);
        static Fn read = std::bit_cast<Fn>(GetProcAddress(
            GetModuleHandleW(L"d3d12.dll"), "D3D12CreateVersionedRootSignatureDeserializer"));
        if (!read || !root)
            return;
        Microsoft::WRL::ComPtr<ID3D12VersionedRootSignatureDeserializer> view;
        if (FAILED(read(blob, bytes, IID_PPV_ARGS(&view))))
            return;
        const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *desc = nullptr;
        if (FAILED(view->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_0, &desc)) || !desc)
            return;
        Layout layout;
        auto &d = desc->Desc_1_0;
        layout.flags = d.Flags;
        layout.known = true;
        for (UINT i = 0; i < d.NumParameters && i < layout.cbvs.size(); ++i) {
            auto &p = d.pParameters[i];
            if (p.ParameterType != D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)
                continue;
            UINT64 start = 0;
            for (UINT j = 0; j < p.DescriptorTable.NumDescriptorRanges; ++j) {
                auto &range = p.DescriptorTable.pDescriptorRanges[j];
                if (range.OffsetInDescriptorsFromTableStart != D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND)
                    start = range.OffsetInDescriptorsFromTableStart;
                UINT64 end = start + range.NumDescriptors;
                if (range.RangeType == D3D12_DESCRIPTOR_RANGE_TYPE_CBV &&
                    range.NumDescriptors != UINT_MAX)
                    for (UINT64 k = start; k < end && k < 32; ++k)
                        layout.cbvs[i] |= 1u << k;
                start = end;
            }
        }
        root->SetPrivateData(id, sizeof(layout), &layout);
    }
};
} // namespace replay
