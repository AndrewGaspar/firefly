#pragma once
#include <windows.h>
#include <atomic>
#include <chrono>

namespace fg::delivery {
using Clock = std::chrono::steady_clock;

// Transfer just the deadline, from this logical Present's last FG step to
// the hook that owns the original Present. No resources change ownership.
inline thread_local Clock::time_point deferred{};
// The next Present waits for delivery before reusing the physical buffer.
// Carry the real flip time back too, even if a different game thread presents.
inline std::atomic<Clock::time_point> started{};

inline std::atomic<bool> unavailable{};

inline bool enabled() {
    static const bool async = [] {
        char v[2]{};
        return !(GetEnvironmentVariableA("QUIVER_LAB", nullptr, 0) &&
               GetEnvironmentVariableA("QUIVER_LAB_RUN_DIR", nullptr, 0) &&
               GetEnvironmentVariableA("QUIVER_MFG_ASYNC", v, 2) == 1 && v[0] == '0');
    }();
    return async && !unavailable.load();
}

inline Clock::time_point wait(Clock::time_point due) {
    using namespace std::chrono;
    auto now = Clock::now();
    while (now < due) {
        const auto us = duration_cast<microseconds>(due - now).count();
        if (us >= 1600) Sleep(DWORD((us - 600) / 1000));
        else if (us >= 150) SwitchToThread();
        else YieldProcessor();
        now = Clock::now();
    }
    return now;
}
}
