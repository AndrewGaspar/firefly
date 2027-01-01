#pragma once

// Read-only extension to the standalone camera probe. Invoke immediately
// after the verified PrepareRenderFrameJob, before scheduling the draw.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace scheduler {
namespace detail {
using Byte = unsigned char;
using Tick = unsigned long long;

template<class T>
T read(const Byte* base, size_t offset) {
    T value;
    std::memcpy(&value, base + offset, sizeof value);
    return value;
}

inline FILE* open() {
    char enabled[2]{};
    if (!GetEnvironmentVariableA("QUIVER_LAB", nullptr, 0) ||
        !GetEnvironmentVariableA("QUIVER_LAB_RUN_DIR", nullptr, 0) ||
        GetEnvironmentVariableA("FIREFLY_SCHEDULER", enabled, sizeof enabled) != 1 ||
        enabled[0] != '1') return nullptr;
    auto* out = std::fopen("firefly-scheduler.csv", "w");
    if (out) {
        std::fputs("ms,thread,frame,render,draw,outer,simulation,phase,multiplier,"
                   "context_dt,game_dt,other_dt,game_time,other_time\n", out);
        std::fflush(out);
    }
    return out;
}
} // namespace detail

inline void sample(const unsigned char* image, const void* record) {
    using namespace detail;
    static FILE* out = detail::open();
    if (!out || !record) return;
    // The camera probe checks the executable and the entire prepare
    // routine before installing its hook. This routine has just dereferenced
    // the same context to copy the two clocks into the frame record.
    const auto* context = read<const Byte*>(image, 0x6433108);
    const auto* frame = static_cast<const Byte*>(record);
    if (!context) return;
    const auto number = read<Tick>(frame, 0);
    if (number >= 90000) return;
    std::fprintf(out, "%llu,%lu,%llu,%llu,%llu,%llu,%llu,%u,%.9g,%.9g,%.9g,%.9g,%llu,%llu\n",
                 GetTickCount64(), GetCurrentThreadId(), number,
                 read<Tick>(image, 0x3650bb0), read<Tick>(image, 0x35c5590),
                 read<Tick>(context, 0x40), read<Tick>(context, 0x48),
                 read<unsigned>(context, 0x50), read<float>(context, 0xd8),
                 read<float>(context, 0xf8), read<float>(frame, 0x6920),
                 read<float>(frame, 0x6998), read<Tick>(frame, 0x6910),
                 read<Tick>(frame, 0x6988));
    if ((number & 31) == 0) std::fflush(out);
}
} // namespace scheduler
