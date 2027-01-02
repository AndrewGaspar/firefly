#pragma once
#include <cstdint>

namespace eyes {
struct Frame {
    uint64_t number{}; // engine render frame
    uint64_t pair{};   // monotonically increasing, shared across both eyes
    unsigned eye{};    // 0 left, 1 right
    bool stereo{};     // false for mono, startup, unsupported build, invalid pair
    bool reset{};      // invalidate temporal data on discontinuity
    bool swap{};       // presentation order, never camera order
    float separation{}, convergence{};
    bool suppress{}; // right Present only, input resolution changed between eyes
    bool retired{};  // queued before disable, never combine with new views
    // Common unjittered NDC displacement and magnification, latched on
    // the left. The glass plane is convergence * headScale from either eye.
    float headX{}, headY{}, headScale{1.f}, previousHeadScale{1.f};
};
void init();
bool available();
const char *issue();
Frame begin(uint64_t number);  // scheduler calls once before deciding whether to freeze
void cancel(uint64_t number);  // scheduler calls if the freeze fails
Frame frame(uint64_t number);  // engine camera setup, safe on any thread
void publish(uint64_t number); // engine render scene setup, exactly once
Frame render();                // temporal hooks, current rendering frame
void inputExtent(const Frame& frame, unsigned width, unsigned height);
Frame present();               // presenter calls exactly once per application frame
void reset();                  // drop pending pairs, e.g. at resize
} // namespace eyes
