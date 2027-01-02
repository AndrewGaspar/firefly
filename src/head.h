#pragma once
#include <cstdint>

namespace head {
enum class Status { off, centred, tracked, held, measuring, timedOut, missing };
struct Shift {
    float x{}, y{}, scale{1};
    bool reset{};
};

// Called once at camera setup for a new left view. The caller keeps this
// immutable result for both eyes. Repeated requests do not resample.
Shift sample(uint64_t pair, bool cut, float aspect, bool aiming = false);
void suspend();
Status status();
void recenter();
void clear();
bool takeCentre(float (&xyz)[3]);
} // namespace head
