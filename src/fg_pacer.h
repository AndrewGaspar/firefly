#pragma once
#include "fg_metrics.h"
#include "fg_delivery.h"
#include "fg_interval.h"
#include "log.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>

namespace fg {
// Optional cap in physical presents/sec. Schedule from Present *entry*, so
// time blocked in DXGI counts toward the interval. Do not catch up a missed
// deadline by issuing a burst. Leave history resets and loading screens alone.
struct Pacer {
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous{}, group{};
    PairInterval cadence{};
    PairInterval::Duration target{};
    unsigned multiplier{};
    bool awaiting{};
    UINT intervals{}, late{};
    double sumMs{}, sumSquares{};
    int hz{};
    void configure(int cap, bool lab, unsigned slots) {
        static const int labRate = [lab] {
            if (!lab) return 0;
            char value[8]{};
            DWORD n = GetEnvironmentVariableA("FIREFLY_FG_HZ", value, sizeof value);
            if (!n || n >= sizeof value) return 0;
            int rate{};
            auto [end, error] = std::from_chars(value, value + n, rate);
            if (error != std::errc{} || end != value + n || rate < 60 || rate > 480) return 0;
            return rate;
        }();
        if (cap < 0) slots = 0;
        if (cap == 0) cap = labRate;
        if (cap < 60 || cap > 480) cap = 0;
        if (hz == cap && multiplier == slots) return;
        *this = {};
        hz = cap;
        multiplier = slots;
        modLog(MOD_NAME " DLSS-G cap=%d Hz", hz);
    }
    void reset() {
        previous = group = {};
        cadence = {};
        target = {};
        awaiting = false;
    }
    void observe(Clock::time_point now) {
        using namespace std::chrono;
        if (previous != Clock::time_point{} && now > previous && now - previous < milliseconds(80)) {
            const auto spacing = interval();
            const double ms = duration<double, std::milli>(now - previous).count();
            sumMs += ms;
            sumSquares += ms * ms;
            if (spacing.count() && now - previous > spacing * 3 / 2) ++late;
            if (++intervals == 600) {
                auto mean = sumMs / intervals;
                auto sigma = std::sqrt(std::max(0., sumSquares / intervals - mean * mean));
                modLog(MOD_NAME " DLSS-G pacing targetHz=%d callsHz=%.1f meanMs=%.3f stddevMs=%.3f late=%u",
                       hz, 1000. / mean, mean, sigma, late);
                intervals = late = 0;
                sumMs = sumSquares = 0;
            }
        }
        previous = now;
    }

    PairInterval::Duration interval() const {
        using namespace std::chrono;
        return std::max(hz ? nanoseconds(1000000000 / hz) : nanoseconds{}, target);
    }

    void present(bool first, bool final) {
        using namespace std::chrono;
        if (!hz && !multiplier && !metrics::requested()) return;
        if (awaiting) {
            observe(delivery::started.load());
            awaiting = false;
        }
        auto now = Clock::now();
        if (multiplier && first) {
            auto render = delivery::enabled() ? nanoseconds{} : duration_cast<nanoseconds>(now - previous);
            target = cadence.update(duration_cast<nanoseconds>(now - group), multiplier, render);
            group = now;
        }
        const auto due = previous + interval();
        if (now < due) {
            if (final && multiplier >= 3 && delivery::enabled()) {
                delivery::deferred = due;
                awaiting = true;
                return;
            }
            now = delivery::wait(due);
        }
        observe(now);
    }
};
}
