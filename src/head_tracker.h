#pragma once
#include "head.h"
#include "head_page.h"

namespace head {
struct Panel {
    float width, distance, motion, reach;
    bool holdAim;
    Point centre;
    bool operator==(const Panel&) const = default;
    bool valid() const {
        return width >= .2f && width <= 3 && distance >= .2f && distance <= 3 && motion >= 0 && motion <= 2 &&
               reach >= 0 && reach <= .3f && std::abs(centre.x) <= 1 && std::abs(centre.y) <= 1 &&
               (centre.z == 0 || (centre.z >= .2f && centre.z <= 3));
    }
    Point rest() const { return {centre.x, centre.y, centre.z ? centre.z : distance}; }
};

enum class Action { none, measure, clear };

inline float ease(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3 - 2 * x);
}
inline float bound(float delta, float limit) {
    if (!(limit > 0)) return 0;
    const float half = limit * .5f;
    if (std::abs(delta) <= half) return delta;
    return std::copysign(half * (1 + std::tanh((std::abs(delta) - half) / half)), delta);
}

// A panel-sized window on the existing convergence plane. The camera
// integration converts these common lens shifts into world translation.
// No yaw, roll or change of eye separation is inferred from the viewer.
inline Shift project(const Panel& p, float aspect, Point viewer, Point rest, float lateral) {
    auto move = [&](float d) { return bound(d * p.motion, p.reach); };
    const float x = lateral * move(viewer.x - rest.x) * 2 / p.width;
    const float y = lateral * move(viewer.y - rest.y) * 2 * aspect / p.width;
    const float scale = 1 + move(viewer.z - rest.z) / rest.z;
    return {std::clamp(x, -.9f, .9f), std::clamp(y, -.9f, .9f), std::clamp(scale, .5f, 1.5f)};
}

// Owned by the left-camera producer. Use monotonic seconds throughout.
// All smoothing concerns transitions. Normal tracking uses the measured
// midpoint directly, with no additional low-pass filter or prediction.
class Tracker {
    Panel panel{};
    std::optional<Point> seat, pending;
    Point shown{}, from{};
    std::optional<Sample> previous;
    double lastTime{}, fresh = -10, transition{}, requested{}, first{}, timeoutUntil{};
    double sumX{}, sumY{}, sumZ{};
    unsigned count{};
    uint64_t lastPair{};
    Shift shift{};
    float aim{};
    Status state = Status::off;
    bool measuring{}, live{};

    void measure(double now, bool changed, bool& reset) {
        if (now - requested >= 5) {
            timeoutUntil = now + 2;
            measuring = false;
        } else if (state != Status::tracked || now - transition < .4) {
            count = 0;
        } else if (changed) {
            if (!count) {
                first = now;
                sumX = sumY = sumZ = 0;
            }
            const auto v = previous->midpoint;
            sumX += v.x;
            sumY += v.y;
            sumZ += v.z;
            if (++count >= 10 && now - first >= .5) {
                Point c{float(sumX / count), float(sumY / count), float(sumZ / count)};
                if (std::abs(c.x) > 1 || std::abs(c.y) > 1 || c.z < .2f || c.z > 3)
                    count = 0;
                else {
                    seat = pending = c;
                    reset = true;
                    measuring = false;
                }
            }
        }
    }

  public:
    Status status() const {
        if (measuring) return Status::measuring;
        if (lastTime < timeoutUntil) return Status::timedOut;
        return state;
    }

    std::optional<Point> takeCentre() {
        auto c = pending;
        pending.reset();
        return c;
    }

    void suspend() {
        // Explicit calibration survives deactivation. Live pose and
        // freshness do not. Require another advancing writer on resume.
        auto oldSeat = seat;
        auto oldPanel = panel;
        *this = {};
        panel = oldPanel;
        seat = oldSeat;
    }

    Shift begin(uint64_t pair, bool cut, float aspect, bool aiming, const Panel& p,
                std::optional<Sample> sample, double now, Action action = Action::none) {
        if (pair && pair == lastPair) return shift;
        if (!pair || pair < lastPair || !std::isfinite(now) || now < lastTime ||
            !(aspect > 0 && std::isfinite(aspect)) || !p.valid())
            return {};

        bool reset = cut || !lastPair || pair != lastPair + 1 || panel != p;
        const bool newSeat = panel.centre != p.centre || panel.distance != p.distance;
        panel = p;
        if (newSeat) {
            seat.reset();
            measuring = false;
        }
        if (action != Action::none) {
            measuring = action == Action::measure;
            requested = now;
            count = 0;
            timeoutUntil = 0;
            if (action == Action::clear) {
                pending = Point{};
                seat = Point{0, 0, p.distance};
                reset = true;
            }
        }
        auto rest = seat.value_or(p.rest());
        if (!lastPair ||
            ((newSeat || action == Action::clear) && state != Status::tracked && state != Status::held))
            shown = from = rest;

        // A stale file may still contain a valid tracked pose. Two distinct
        // even sequences are necessary before a new source is trusted.
        const bool changed = sample && (!previous || previous->sequence != sample->sequence);
        if (changed) {
            live = previous.has_value();
            previous = sample;
            fresh = now;
        }
        const bool tracking = live && previous->tracked && now - fresh < .5;
        const auto next = tracking                                ? Status::tracked
                          : live && now - fresh < 3               ? Status::held
                          : previous && !live && now - fresh < .5 ? Status::centred
                                                                  : Status::missing;
        if (next != state) {
            from = shown;
            state = next;
            transition = now;
        }
        if (state != Status::held) {
            const Point target = tracking ? previous->midpoint : rest;
            const auto t = ease(float((now - transition) / .4));
            auto lerp = [t](float a, float b) { return std::lerp(a, b, t); };
            shown = {lerp(from.x, target.x), lerp(from.y, target.y), lerp(from.z, target.z)};
        }
        if (measuring) measure(now, changed, reset);
        rest = seat.value_or(p.rest());
        const float step = reset ? 1.f : float((now - lastTime) / .3);
        aim = std::clamp(aim + (aiming && p.holdAim ? step : -step), 0.f, 1.f);
        shift = project(p, aspect, shown, rest, 1 - ease(aim));
        shift.reset = reset;
        lastPair = pair;
        lastTime = now;
        return shift;
    }
};
} // namespace head
