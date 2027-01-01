#pragma once
// Offline prototype. Inputs are synthetic panel coordinates in metres.
// No page mapping, sensor APIs, game hooks, settings changes or graphics work.
#include "../../src/eye_camera.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace window_view {
struct Point {
    float x{}, y{}, z{};
};
struct Sample {
    unsigned sequence{}; // even sequence from a consistent snapshot
    bool tracked{};
    Point left{}, right{};
};
struct Panel {
    float width = .597f;
    Point seat{0, 0, .6f};
    float motion = .25f, reach = .040f;
    bool holdAim = true;
};
enum class Status { centred, tracked, held };
enum class Seat { none, measure, clear };
struct Viewer {
    Status status{};
    Point movement{}; // metres, relative to the seat after gain and limit
    Point seat{};
    bool reset{}, measuring{}, timedOut{};
};
struct Projection {
    // Along axisX (screen left), up, axisZ (forward), in world units.
    Point translation{};
    float scale{}, shiftX{}, shiftY{}, convergence{};
};
struct Pair {
    uint64_t id{}, left{};
    Viewer viewer{};
    Projection eye[2]{};
};

inline float ease(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3 - 2 * x);
}
inline float bounded(float x, float reach) {
    if (!(reach > 0))
        return 0;
    const float half = reach / 2;
    if (std::abs(x) <= half)
        return x;
    return std::copysign(half * (1 + std::tanh((std::abs(x) - half) / half)), x);
}
inline bool plausible(Point p) {
    return std::abs(p.x) <= 2 && std::abs(p.y) <= 2 && p.z >= .1f && p.z <= 5;
}
inline std::optional<Point> midpoint(const Sample &s) {
    const auto l = s.left, r = s.right;
    if (s.sequence & 1 || !plausible(l) || !plausible(r))
        return {};
    const float span = std::hypot(l.x - r.x, l.y - r.y, l.z - r.z);
    if (span <= .001f || span > .2f)
        return {};
    return Point{(l.x + r.x) / 2, (l.y + r.y) / 2, (l.z + r.z) / 2};
}

// The panel sits at the existing convergence plane. At the nominal seat this
// reduces to eyes::lens. Vertical scale follows the active picture aspect.
// The shift excludes jitter. Add it to the engine's already paired sample.
inline Projection project(const eyes::Frame &f, const eyes::Camera &camera, const Panel &panel,
                          const Viewer &viewer) {
    const float px = camera.projection[0], py = camera.projection[5];
    const Point d = viewer.movement;
    const float scale = 1 + d.z / viewer.seat.z;
    const float x = 2 * d.x / panel.width;
    const float y = 2 * d.y / panel.width * py / -px;
    const auto stereo = eyes::lens(f, px);
    return {{x * f.convergence / px + stereo.distance, y * f.convergence / py,
             -d.z * f.convergence / viewer.seat.z},
            scale,
            x + stereo.shift,
            y,
            scale * f.convergence};
}

class Tracker {
    std::optional<Pair> last;
    std::optional<unsigned> sequence;
    std::optional<Point> seat;
    Status status{};
    Point shown{}, from{}, sum{};
    double time{}, fresh = -10, heard = -10, transition{}, request{}, start{};
    float aiming{};
    bool measuring{}, writerSeen{};
    unsigned count{};

    Viewer observe(const Panel &p, const Sample *s, double now, bool aim, bool cut, Seat action) {
        auto rest = seat.value_or(p.seat);
        if (!last)
            shown = from = rest;
        auto head = s ? midpoint(*s) : std::nullopt;
        const bool changed = head && sequence != s->sequence;
        if (changed) {
            // An abandoned page can still claim to have a viewer. Wait
            // for a second sequence before moving from the nominal seat.
            writerSeen = sequence.has_value();
            sequence = s->sequence;
            fresh = heard = now;
        }
        const bool tracking = writerSeen && head && s->tracked && now - fresh < .5;
        auto next = tracking ? Status::tracked : writerSeen && now - heard < 3 ? Status::held : Status::centred;
        if (next != status) {
            from = shown;
            status = next;
            transition = now;
        }
        if (status != Status::held) {
            auto target = tracking ? *head : rest;
            const float k = ease(float((now - transition) / .4));
            auto lerp = [k](float a, float b) { return std::lerp(a, b, k); };
            shown = {lerp(from.x, target.x), lerp(from.y, target.y), lerp(from.z, target.z)};
        }
        bool reset = cut || !last, timedOut = false;
        if (action == Seat::clear) {
            seat.reset();
            reset = true;
            measuring = false;
            if (status == Status::centred)
                shown = from = p.seat;
        } else if (action == Seat::measure) {
            measuring = true;
            request = now;
            count = 0;
        }
        if (measuring) {
            if (now - request >= 5) {
                timedOut = true;
                measuring = false;
            } else if (!tracking || now - transition < .4) {
                count = 0;
            } else if (changed) {
                if (!count) {
                    start = now;
                    sum = {};
                }
                sum.x += head->x;
                sum.y += head->y;
                sum.z += head->z;
                if (++count >= 10 && now - start >= .5) {
                    seat = Point{sum.x / count, sum.y / count, sum.z / count};
                    reset = true;
                    measuring = false;
                }
            }
        }
        rest = seat.value_or(p.seat);
        const bool hold = aim && p.holdAim;
        const float step = reset ? 1.f : float((now - time) / .3);
        aiming = std::clamp(aiming + (hold ? step : -step), 0.f, 1.f);
        const float lateral = 1 - ease(aiming);
        auto move = [&](float delta, float limit) { return bounded(delta * p.motion, limit); };
        Point d{lateral * move(shown.x - rest.x, p.reach), lateral * move(shown.y - rest.y, p.reach),
                move(shown.z - rest.z, std::min(p.reach, .8f * rest.z))};
        return {status, d, rest, reset, measuring, timedOut};
    }

  public:
    // One producer on the left render. Keep the immutable result with the
    // matching pose record for both eyes. A repeated call cannot resample.
    std::optional<Pair> begin(eyes::Frame f, const eyes::Camera &camera, const Panel &p,
                              const Sample *sample, double now, bool aim = false,
                              Seat action = Seat::none) {
        if (!f.stereo || !f.pair || f.eye > 1)
            return {};
        if (last && f.pair == last->id) {
            if (f.number != last->left + f.eye)
                return {};
            return last;
        }
        if (f.eye || (last && (f.pair < last->id || now < time)) || !std::isfinite(now) ||
            !eyes::valid(camera) || camera.projection[0] >= 0 || !(camera.projection[5] > .001f) ||
            !std::isfinite(camera.projection[5]) || !plausible(p.seat) ||
            !(p.width >= .1f && p.width <= 5) || !(p.motion >= 0 && p.motion <= 2) ||
            !(p.reach >= 0 && p.reach <= .5f) || !(f.convergence > 0 && f.convergence <= 1000) ||
            !(f.separation >= 0 && f.separation <= 1))
            return {};
        const bool gap = last && (f.pair != last->id + 1 || f.number != last->left + 2);
        Pair out{f.pair, f.number, observe(p, sample, now, aim, f.reset || gap, action)};
        for (f.eye = 0; f.eye < 2; ++f.eye)
            out.eye[f.eye] = project(f, camera, p, out.viewer);
        time = now;
        last = out;
        return out;
    }
};
} // namespace window_view
