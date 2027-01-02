#pragma once
#include "eyes.h"
#include "fg_metrics.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace fg {
// Fenced lab samples of the exact R16G16_FLOAT motion guide delivered to
// each feature. Retain aggregate statistics only, in render-pixel units.
class MotionSamples {
    metrics::Patches patches;
    eyes::Frame sample{};
    UINT width{}, height{};
    static bool requested() {
        static const bool yes = [] {
            wchar_t flag[2]{};
            return GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) &&
                   (metrics::requested() ||
                    (GetEnvironmentVariableW(L"QUIVER_PAIR_TRACE", flag, 2) == 1 && flag[0] == L'1'));
        }();
        return yes;
    }
public:
    void record(ID3D12GraphicsCommandList* list, ID3D12Resource* motion, const eyes::Frame& frame,
                UINT w, UINT h) {
        if (!frame.stereo || frame.pair % 10 || !requested() || !motion || !list) return;
        auto d = motion->GetDesc();
        if (d.Format != DXGI_FORMAT_R16G16_FLOAT || d.Width != w || d.Height != h ||
            w < 2 * patches.width || h < 2 * patches.height) return;
        if (!patches.readback) {
            Microsoft::WRL::ComPtr<ID3D12Device> device;
            if (FAILED(motion->GetDevice(IID_PPV_ARGS(&device))) ||
                !patches.prepare(device.Get(), d.Format, 0)) return;
        }
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition = {motion, 0, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1, &b);
        patches.sample(list, motion, 0);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(1, &b);
        sample = frame;
        width = w;
        height = h;
    }

    // Called only after the frame's submission fence has completed.
    void report(const char* label = "FG") {
        if (!sample.stereo) return;
        sample.stereo = false;
        unsigned short* values{};
        D3D12_RANGE range{0, patches.bytes};
        if (FAILED(patches.readback->Map(0, &range, reinterpret_cast<void**>(&values)))) return;
        double x{}, y{}, absolute{};
        struct Region { double x{}, y{}; UINT valid{}; } grid[9]{};
        UINT valid{}, moving{};
        for (UINT i = 0; i < patches.bytes / 4; ++i) {
            const float dx = float(std::bit_cast<_Float16>(values[2 * i])) * width;
            const float dy = float(std::bit_cast<_Float16>(values[2 * i + 1])) * height;
            if (!(std::abs(dx) < width && std::abs(dy) < height)) continue;
            ++valid;
            x += dx;
            y += dy;
            auto& tile = grid[i / (patches.tile / 4)];
            tile.x += dx;
            tile.y += dy;
            ++tile.valid;
            absolute += std::abs(dx) + std::abs(dy);
            moving += std::abs(dx) + std::abs(dy) > .25f;
        }
        D3D12_RANGE none{};
        patches.readback->Unmap(0, &none);
        const auto n = std::max(1u, valid);
        modLog("%s motion frame=%llu pair=%llu eye=%u valid=%u moving=%u mean=%.5g,%.5g abs=%.5g",
               label, sample.number, sample.pair, sample.eye, valid, moving, x/n, y/n, absolute/n);
        if (!(sample.pair % 100)) {
            for (auto& tile : grid) {
                const auto count = std::max(1u, tile.valid);
                tile.x /= count;
                tile.y /= count;
            }
            modLog("%s grid frame=%llu pair=%llu eye=%u x=%.3g,%.3g,%.3g,%.3g,%.3g,%.3g,%.3g,%.3g,%.3g "
                   "y=%.3g,%.3g,%.3g,%.3g,%.3g,%.3g,%.3g,%.3g,%.3g",
                   label, sample.number, sample.pair, sample.eye, grid[0].x, grid[1].x, grid[2].x, grid[3].x,
                   grid[4].x, grid[5].x, grid[6].x, grid[7].x, grid[8].x, grid[0].y, grid[1].y,
                   grid[2].y, grid[3].y, grid[4].y, grid[5].y, grid[6].y, grid[7].y, grid[8].y);
        }
    }
};
} // namespace fg
