#pragma once
#include "eyes.h"
#include "ngx.h"
#include "log.h"
#include <atomic>
#include <utility>

namespace dlss::motion {
inline bool trace() {
    static const bool enabled = [] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) &&
            GetEnvironmentVariableW(L"QUIVER_PAIR_TRACE", value, 2) == 1 && *value == L'1';
    }();
    return enabled;
}

inline void skipped(UINT64 pair, const char* reason) {
    static std::atomic<unsigned> count;
    if (trace() || count.fetch_add(1, std::memory_order_relaxed) < 6)
        modLog("DLSS motion pair=%llu skipped=%s", pair, reason);
}

struct Input {
    UINT64 token{};
    eyes::Frame eye{};
    ID3D12Resource *depth{}, *vectors{};
    UINT width{}, height{};
    ID3D12Resource* (*record)(UINT64, ID3D12GraphicsCommandList*){};
};

// Streamline calls the driver synchronously, but can skip evaluation or
// invoke a different feature. Never let borrowed pointers escape that call.
inline thread_local Input* current;
struct Scope {
    Input input;
    Input* previous;
    explicit Scope(Input source) : input(source), previous(std::exchange(current, &input)) {}
    ~Scope() {
        if (input.record && current == &input)
            skipped(input.eye.pair, "missing-ngx");
        current = previous;
    }
    Scope(const Scope&) = delete;
};

// Streamline passes its D3D12 pointers through the void* overload on both
// supported ABIs. Restore the exact map entry even if NGX returns an error.
struct Override {
    static constexpr auto key = "MotionVectors";
    ngx::Params params;
    void* original{};
    bool applied{};
    Override(ngx::Params p, void* list, const eyes::Frame& eye, bool reset) : params(p) {
        auto* input = std::exchange(current, nullptr);
        if (!input || !input->record) return;
        if (reset || !list || !eye.stereo || eye.eye != 1 || eye.suppress || eye.retired ||
            !input->eye.stereo || input->eye.eye != 1 || eye.reset || input->eye.reset ||
            eye.number != input->eye.number || eye.pair != input->eye.pair) {
            skipped(input->eye.pair, "history");
            return;
        }
        void* depth{};
        UINT width{}, height{};
        auto mvResult = p.call<UINT>(8, key, &original);
        auto dResult = p.call<UINT>(8, "Depth", &depth);
        auto wResult = p.call<UINT>(12, "DLSS.Render.Subrect.Dimensions.Width", &width);
        auto hResult = p.call<UINT>(12, "DLSS.Render.Subrect.Dimensions.Height", &height);
        if (mvResult != 1 || !original || original != input->vectors ||
            dResult != 1 || !depth || depth != input->depth ||
            wResult != 1 || hResult != 1 || width != input->width || height != input->height) {
            if (!trace()) {
                skipped(eye.pair, "parameters");
                return;
            }
            modLog("DLSS motion pair=%llu skipped=parameters mv=%#x/%p/%p depth=%#x/%p/%p "
                   "extent=%#x,%#x/%ux%u/%ux%u", eye.pair, mvResult, original, input->vectors,
                   dResult, depth, input->depth, wResult, hResult, width, height, input->width, input->height);
            return;
        }
        auto* corrected = input->record(input->token, static_cast<ID3D12GraphicsCommandList*>(list));
        if (!corrected || corrected == original) {
            skipped(eye.pair, "recorder");
            return;
        }
        p.ptr(key, corrected);
        applied = true;
    }
    ~Override() { if (applied) params.ptr(key, original); }
    Override(const Override&) = delete;
};
} // namespace dlss::motion
