#pragma once
#include "axial_pair.h"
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
    void (*confirm)(UINT64, ID3D12GraphicsCommandList*, const eyes::Frame&){};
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
    void* expected{};
    const Input* candidate{};
    ID3D12GraphicsCommandList* command{};
    bool applied{};
    Override(ngx::Params p, void* list, const eyes::Frame& eye, bool reset) : params(p) {
        auto* input = std::exchange(current, nullptr);
        if (!input || !input->token) return;
        if (reset || !list || !p.object || !sameView(input->eye, eye) ||
            bool(input->record) != bool(eye.eye) || !input->width || !input->height) {
            if (input->eye.eye) skipped(input->eye.pair, "history");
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
        command = static_cast<ID3D12GraphicsCommandList*>(list);
        if (!eye.eye) {
            // A left view contributes depth only. It must have a matching
            // NGX evaluation but must never replace its own motion guide.
            expected = original;
            candidate = input;
            return;
        }
        auto* corrected = input->record(input->token, command);
        if (!corrected || corrected == original) {
            skipped(eye.pair, "recorder");
            return;
        }
        p.ptr(key, corrected);
        applied = true;
        expected = corrected;
        candidate = input;
    }

    // Success counts once, within the consuming SL scope. Do not grant a
    // receipt to an unrelated evaluation or a silently rejected binding.
    void complete(bool success) {
        const auto* input = std::exchange(candidate, nullptr);
        if (!success || !input || !input->confirm) return;
        void *actual{}, *depth{};
        if (params.call<UINT>(8, key, &actual) == 1 && actual == expected &&
            params.call<UINT>(8, "Depth", &depth) == 1 && depth == input->depth)
            input->confirm(input->token, command, input->eye);
    }
    ~Override() { if (applied) params.ptr(key, original); }
    Override(const Override&) = delete;
};
} // namespace dlss::motion
