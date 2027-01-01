#pragma once
#include "eyes.h"

// The input to this queue is *presented* game frames. Two worker threads
// may already be recording the following pair. Never sample their cameras
// or the live swap setting to determine the order of a completed pair.
namespace stereo {
enum class Action { flat, repeat, pair };
struct Output {
    Action action{};
    uint64_t left{}, right{}; // engine frame numbers, for validation
    bool swap{};
    uint64_t pair{};
};
class Pairing {
    eyes::Frame previous{};
    Output displayed{};

public:
    void clear() { *this = {}; }

    Output next(const eyes::Frame& now) {
        Output result{};
        if (!now.stereo || now.retired || now.eye > 1) {
            clear();
            return result;
        }
        const bool adjacent = previous.stereo && previous.number + 1 == now.number;
        if (now.eye == 0) {
            // Preserve DXGI buffer rotation even on engines which index
            // buffers by game frame instead of querying the chain.
            if (adjacent && previous.eye == 1 && displayed.action != Action::flat &&
                !now.reset && previous.pair + 1 == now.pair) {
                result = displayed;
                result.action = Action::repeat;
            }
        } else if (adjacent && previous.eye == 0 && now.pair == previous.pair &&
                   now.swap == previous.swap && now.separation == previous.separation &&
                   now.convergence == previous.convergence && now.reset == previous.reset) {
            // A live AA change can rebuild DLSS between the two views.
            // Prefer the last complete image for one pair only. Recurring
            // dynamic-resolution changes must never freeze the display.
            if (now.suppress && !now.reset && displayed.action == Action::repeat &&
                displayed.pair + 1 == now.pair) {
                result = displayed;
            } else {
                result = {Action::pair, previous.number, now.number, now.swap, now.pair};
            }
        }
        displayed = result;
        previous = now;
        return result;
    }
};
}
