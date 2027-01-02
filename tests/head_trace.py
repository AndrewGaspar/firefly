#!/usr/bin/env python3
"""Verify a fixed-resolution QUIVER_PAIR_TRACE synthetic tracker series.

Each stages.json entry records the preceding game pair, x/y/z in panel mm,
optional ramp in seconds, and stale=true when publication stops. Use a
centred, uncalibrated seat, no aiming, a neutral start and at least one
off-centre hold before loss. Keep the page still for >=1 s after each
ramp, stale >=4.5 s and the last pose >=2 s. No sensor access required.
"""

import argparse
import json
import math
import sys

import pair_trace


REST = (0., 0., 1.)


def expected(stage, camera, width, distance, gain, reach):
    def move(delta):
        value, half = delta * gain, reach / 2
        if abs(value) <= half:
            return value
        return math.copysign(half * (1 + math.tanh(abs(value) / half - 1)), value)

    aspect = -float(camera["p11"]) / float(camera["p00"])
    x = move(stage["x"]) * 2 / width
    y = move(stage["y"]) * 2 * aspect / width
    z = move(stage["z"] - distance) / distance
    if not all(map(math.isfinite, (x, y, z))):
        raise ValueError("nonfinite synthetic pose")
    return max(-.9, min(.9, x)), max(-.9, min(.9, y)), 1 + max(-.5, min(.5, z))


def check(lines, stages, render_size, width=597., distance=600., gain=1., reach=200., check_fov=False):
    if not stages or not all(v > 0 and math.isfinite(v) for v in (width, distance, gain, reach)):
        raise ValueError("expected stages and a positive panel geometry")
    frames, presents = pair_trace.parse(lines)
    cameras = {int(c["pair"]): c for frame in frames.values() for c in frame.get("pair-camera", [])
               if c["eye"] == "0"}
    marks = [stage["pair"] for stage in stages]
    if any(a >= b for a, b in zip(marks, marks[1:])) or any(i not in cameras for i in marks):
        raise ValueError("stage boundaries must reference increasing traced pairs")
    first = marks[0]
    ticks = [cameras[i]["tick"] for i in marks]
    ticks.append(ticks[-1] + (4500 if stages[-1].get("stale") else 1750))
    last = max(i for i, c in cameras.items() if c["tick"] <= ticks[-1])
    trace = pair_trace.analyze(frames, presents, first, last, gpu=True, render_size=render_size)
    report = {"ok": False, "first": first, "last": last, "trace": trace, "phases": []}
    if not trace["ok"]:
        return report
    if trace["counts"].get("window_pairs") != last - first + 1:
        raise ValueError("missing tracked camera fields")
    if check_fov:
        # Both games can publish an unchanged scalar angle alongside a
        # zoomed matrix. Test the SL submission independently of geometry.
        residuals = []
        for frame in frames.values():
            for c in frame.get("SL eye", []):
                if first <= int(c["pair"]) <= last and abs(float(c["headScale"]) - 1) > .001:
                    fov = float(c["fov"])
                    error = min(abs(fov - 2 * math.atan2(1, abs(float(c[key])))) for key in ("p00", "p11"))
                    if not error <= .0001:
                        raise ValueError(f"SL field of view disagrees with pair {c['pair']}")
                    residuals.append(error)
        if not residuals:
            raise ValueError("no axial movement for FOV test")
        report["zoomed_views"] = len(residuals)
        report["fov_error_rad"] = max(residuals)
    if expected(stages[0], cameras[first], width, distance, gain, reach) != REST:
        raise ValueError("first stage must be neutral")

    def observed(c):
        return tuple(float(c[key]) for key in ("headX", "headY", "headScale"))

    def plateau(name, start, end, target):
        group = [c for t, c in samples if start <= t <= end]
        if len(group) < 3 or group[-1]["tick"] - group[0]["tick"] < 150:
            raise ValueError(f"{name}: insufficient coverage")
        error = max(math.dist(observed(c), target(c)) for c in group)
        report["phases"].append(dict(name=name, samples=len(group), max_error=error))
        if error > .0001:
            raise ValueError(f"{name}: common pose residual {error:.6g}")

    last_live = None
    tested_loss = False
    for i, stage in enumerate(stages):
        name = stage.get("label", str(i))
        duration = ticks[i+1] - ticks[i]
        samples = [(cameras[p]["tick"] - ticks[i], cameras[p]) for p in range(first, last + 1)
                   if ticks[i] <= cameras[p]["tick"] < ticks[i+1]]
        prior = last_live
        if stage.get("tracked", True) and not stage.get("stale"):
            last_live = stage
        if last_live is None:
            raise ValueError("missing initial live page")

        def tracking(c):
            return expected(last_live, c, width, distance, gain, reach)

        if not stage.get("stale"):
            # Pair stamps precede the actual writer command by up to one pair.
            ramp = 1000 * stage.get("ramp", 0)
            plateau(name, max(550, 200 + ramp), duration - 100, tracking)
            if prior and ramp >= 400 and not stages[i-1].get("stale"):
                # Use the published page's linear interpolation, before
                # projection and the soft motion limit. Allow 150 ms of
                # command-to-pair alignment error on either side.
                moving = False
                for t, camera in samples:
                    if not 0 < t < ramp:
                        continue
                    edges = []
                    for dt in (-150, 150):
                        f = max(0, min(1, (t + dt) / ramp))
                        pose = {k: prior[k] + f * (stage[k] - prior[k]) for k in ("x", "y", "z")}
                        edges.append(expected(pose, camera, width, distance, gain, reach))
                    for actual, a, b in zip(observed(camera), *edges):
                        if not min(a, b)-.0001 <= actual <= max(a, b)+.0001:
                            raise ValueError(f"{name}: pose outside ramp at pair {camera['pair']}")
                    moving |= 150 < t < ramp - 150
                if not moving:
                    raise ValueError(f"{name}: no interior ramp sample")
            continue
        if math.dist(REST, tracking(cameras[marks[i]])) < .01:
            raise ValueError("need a nonzero pose before stopping the page")
        plateau(name + "-held", 600, 2800, tracking)
        plateau(name + "-rest", 3700, duration - 100, lambda c: REST)
        fractions = [(t, math.dist(REST, observed(c)) / math.dist(REST, tracking(c)))
                     for t, c in samples if 2800 < t < 3700]
        transition = [t for t, f in fractions if .001 < f < .999]
        if (not transition or not 180 <= transition[-1] - transition[0] <= 550 or
                any(b > a + .001 for (_, a), (_, b) in zip(fractions, fractions[1:]))):
            raise ValueError("missing smooth return from stale pose")
        report["settling_ms"] = [transition[0], transition[-1]]
        tested_loss = True
    if not tested_loss:
        raise ValueError("no stale stage")
    report["ok"] = True
    return report


def main():
    app = argparse.ArgumentParser(description=__doc__)
    app.add_argument("log")
    app.add_argument("stages")
    app.add_argument("--render-size", required=True, type=int, nargs=2, metavar=("W", "H"),
                     help="Fixed input dimensions to DLSS, per eye")
    app.add_argument("--width", type=float, default=597, help="Panel width in mm")
    app.add_argument("--distance", type=float, default=600, help="Nominal viewing distance in mm")
    app.add_argument("--gain", type=float, default=1)
    app.add_argument("--reach", type=float, default=200, help="Motion limit in mm")
    app.add_argument("--check-fov", action="store_true", help="Check SL scalar FOV during Z movement")
    args = app.parse_args()
    try:
        with open(args.log, errors="replace") as lines, open(args.stages) as plan:
            result = check(lines, json.load(plan), args.render_size, args.width, args.distance,
                           args.gain, args.reach, args.check_fov)
    except (ValueError, KeyError, TypeError, ZeroDivisionError, OSError) as exc:
        result = {"ok": False, "error": str(exc)}
    print(json.dumps(result, indent=2))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
