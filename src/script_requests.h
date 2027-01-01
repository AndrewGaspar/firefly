#pragma once
#include "eyes.h"
#include <cstddef>
#include <span>

namespace gameclock {
// A render layer's request is transient. The mixer consumes it once and
// clears it even on a held right eye where it cannot update the target.
struct RenderLayer {
    uint64_t id, key;
    std::byte unused[0x14];
    float attack, release, current, linear, target, request;
    std::byte tail[0xc];
};
static_assert(sizeof(RenderLayer) == 0x48 && offsetof(RenderLayer, request) == 0x38);

class ScriptRequests {
    static constexpr uint64_t script = 0xddfe72214cfd44acULL;
    uint64_t number{}, pair{}, key{};
    enum class Stage { Empty, Right, Missed, Repeated };
    Stage stage{};
    float attack{}, target{};

    static bool unique(std::span<RenderLayer> layers, const RenderLayer& match) {
        for (const auto& l : layers)
            if (&l != &match && l.id == script && l.key == match.key)
                return false;
        return true;
    }
    bool same(const RenderLayer& l) const {
        return l.id == script && l.key == key && l.release == -1.f &&
               l.attack == attack && l.target == target;
    }

public:
    // Only an unambiguous right/left/right/left pattern can qualify. No
    // addresses survive an update. Prefer the game's request on every left.
    RenderLayer* observe(const eyes::Frame& f, std::span<RenderLayer> layers, bool eligible) {
        if (!eligible || !f.stereo || !f.pair || f.retired || f.reset || f.eye > 1 ||
            layers.empty() || layers.size() > 48) {
            *this = {};
            return nullptr;
        }
        if (f.number != number + 1 || f.pair != pair + (f.eye == 0))
            stage = Stage::Empty;
        number = f.number;
        pair = f.pair;
        const auto prior = stage;
        stage = Stage::Empty;
        if (f.eye) {
            const RenderLayer* candidate = nullptr;
            for (const auto& l : layers) {
                if (l.id != script || !l.key || l.release != -1.f || l.request != l.target ||
                    !(l.target > 0 && l.target <= 1 && l.attack > 0 && l.attack < 30))
                    continue;
                if (candidate || !unique(layers, l))
                    return nullptr;
                candidate = &l;
            }
            if (candidate) {
                stage = prior == Stage::Missed && same(*candidate) ? Stage::Repeated : Stage::Right;
                key = candidate->key;
                attack = candidate->attack;
                target = candidate->target;
            }
        } else if (prior == Stage::Right || prior == Stage::Repeated) {
            for (auto& l : layers) {
                if (!same(l) || l.request != 0 || !unique(layers, l))
                    continue;
                stage = Stage::Missed;
                return prior == Stage::Repeated ? &l : nullptr;
            }
        }
        return nullptr;
    }
};

// Restore a missing request for just this invocation. If the engine
// leaves it in the input buffer, clear it before returning to the caller.
// A replacement layer or an independent request must survive cleanup.
class ScopedRequest {
    RenderLayer* entry;
    uint64_t id{}, key{};
    float weight{};

public:
    explicit ScopedRequest(RenderLayer* layer) : entry(layer) {
        if (entry) {
            id = entry->id;
            key = entry->key;
            weight = entry->target;
            entry->request = weight;
        }
    }
    ScopedRequest(const ScopedRequest&) = delete;
    ScopedRequest& operator=(const ScopedRequest&) = delete;
    ~ScopedRequest() {
        if (entry && entry->id == id && entry->key == key && entry->request == weight)
            entry->request = 0;
    }
};
} // namespace gameclock
