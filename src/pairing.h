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
};
class Pairing {
    eyes::Frame previous{};
    bool complete = false;

public:
    void clear() { *this = {}; }

    Output next(const eyes::Frame& now) {
        Output result{};
        if (!now.stereo || now.eye > 1) {
            clear();
            return result;
        }
        const bool adjacent = previous.stereo && previous.number + 1 == now.number;
        if (now.eye == 0) {
            // Preserve DXGI buffer rotation even on engines which index
            // buffers by game frame instead of querying the chain.
            if (adjacent && complete && !now.reset && previous.pair + 1 == now.pair)
                result = {Action::repeat, previous.number - 1, previous.number, previous.swap};
        } else if (adjacent && previous.eye == 0 && now.pair == previous.pair &&
                   now.swap == previous.swap && now.separation == previous.separation &&
                   now.convergence == previous.convergence && now.reset == previous.reset) {
            result = {Action::pair, previous.number, now.number, now.swap};
        }
        complete = result.action == Action::pair;
        previous = now;
        return result;
    }
};
}
