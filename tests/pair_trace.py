#!/usr/bin/env python3
"""Check independently rendered eye pairs from a QUIVER_PAIR_TRACE=1 lab run."""

import argparse
from collections import Counter, defaultdict
import json
import math
import re
import sys


EVENT = re.compile(r"(pair-clock|pair-camera|pair-render|SL eye|GPU eye|DLSS history|stereo: camera) (.*)")
PRESENT = "stereo: camera"


def parse(lines):
    """Join by engine frame, not line adjacency. CPU workers may be several frames ahead."""
    frames = defaultdict(lambda: defaultdict(list))
    presents = []
    for line in lines:
        event = EVENT.search(line)
        if not event:
            continue
        name, payload = event.groups()
        fields = dict(re.findall(r"(\w+)=([^\s]+)", payload))
        if "frame" not in fields:
            continue
        if name == "pair-camera" and (stamp := re.match(r"\[(\d+) ", line)):
            fields["tick"] = int(stamp[1])
        if name == PRESENT:
            presents.append(fields)
        else:
            frames[int(fields["frame"])][name].append(fields)
    return frames, presents


def vec(row, field):
    values = [float(x) for x in row[field].split(",")]
    if len(values) != 3 or not all(map(math.isfinite, values)):
        raise ValueError(f"invalid {field}")
    return values


def check(lines, first=None, last=None, minimum=10, zero=False, dlss=True, gpu=False, render_size=None):
    return analyze(*parse(lines), first, last, minimum, zero, dlss, gpu, render_size)


def analyze(frames, presents, first=None, last=None, minimum=10, zero=False, dlss=True, gpu=False, render_size=None):
    if render_size and (not dlss or min(render_size) < 1):
        raise ValueError("jitter checks require DLSS and a positive input size")
    errors = Counter()
    examples = {}
    maxima = Counter()
    stats = Counter()

    def require(ok, reason):
        if not ok:
            errors[reason] += 1
            examples.setdefault(reason, current)

    def limit(metric, value, tolerance):
        maxima[metric] = max(maxima[metric], value)
        require(math.isfinite(value) and value <= tolerance, metric)

    def event(name, number, eye):
        records = frames[number][name]
        require(len(records) == 1, f"{name} record count")
        if not records:
            raise ValueError(f"missing {name}")
        row = records[0]
        require(int(row["pair"]) == current and int(row["eye"]) == eye, f"{name} identity")
        return row

    previous = None
    times = []
    ids = []
    for i, right in enumerate(presents):
        if right.get("action") != "pair":
            continue
        current = int(right["pair"])
        if (first is not None and current < first) or (last is not None and current > last):
            continue
        stats["pairs"] += 1
        ids.append(current)
        try:
            if i == 0:
                raise ValueError("left present missing")
            left = presents[i - 1]
            l, r = int(right["left"]), int(right["right"])
            reset = int(right["reset"])
            stats["resets"] += reset
            require(int(left["frame"]) == l and int(right["frame"]) == r == l + 1 and
                    int(left["eye"]) == 0 and int(right["eye"]) == 1 and int(left["pair"]) == current,
                    "present pair identity")
            require(int(left["serial"]) + 1 == int(right["serial"]), "serial order")
            require(int(left["reset"]) == reset and
                    left["requested"] == right["requested"] == right["swap"], "pair settings")
            if previous:
                require(current == previous["pair"] + 1 and l == previous["r"] + 1 and
                        int(left["serial"]) == previous["serial"] + 1, "pair gap or stale frame")
                if not reset:
                    stats["history_links"] += 1
                    require(left["action"] == "repeat" and
                            (int(left["left"]), int(left["right"])) == (previous["l"], previous["r"]) and
                            left["swap"] == previous["swap"],
                            "incomplete pair shown")
            if reset:
                require(left["action"] == "flat", "old eye reused after reset")

            clocks, cameras, handles, jitters = [], [], [], []
            for eye, number in enumerate((l, r)):
                clock = event("pair-clock", number, eye)
                camera = event("pair-camera", number, eye)
                render = event("pair-render", number, eye)
                require(int(camera["reset"]) == int(render["reset"]) == reset, "inconsistent reset")
                require(clock["valid"] == "1", "invalid game clock")
                if gpu:
                    marker = frames[number]["GPU eye"]
                    require(len(marker) == 1, "GPU eye record count")
                    if marker:
                        record = marker[0]
                        require(record["serial"] == (left, right)[eye]["serial"] and
                                int(record["expected"]) == int(record["eye"]) == eye and
                                record["seen"] == record["matched"] == "1" and
                                int(record["evaluated"]) == (number & 0xffffffff), "wrong GPU eye")
                        shift = float(camera["shift"])
                        require(int(record["sign"]) == (shift > 0) - (shift < 0), "wrong GPU projection")
                        stats["gpu_markers"] += 1
                if reset or previous:
                    prior = 0 if reset else previous[("l", "r")[eye]]
                    require(int(camera["prior"]) == prior, "wrong previous camera")
                if dlss:
                    # The game can publish the intended eye at setup and then
                    # read the next worker's pose when setting SR constants.
                    actual = event("SL eye", number, eye)
                    origin = vec(camera, "origin")
                    position = vec(actual, "position")
                    # SL positions are printed with six significant digits.
                    tolerance = max(1e-5, 6e-6 * math.hypot(*origin))
                    limit("streamline_origin_error", math.dist(position, origin), tolerance)
                    px, py = map(float, actual["proj"].split(","))
                    # The convergence shift is relative to the shared window.
                    # SL receives the unjittered projection of the whole view.
                    sx = float(camera.get("headX", 0)) + float(camera["shift"])
                    sy = float(camera.get("headY", 0))
                    limit("streamline_projection_error", math.hypot(px - sx, py - sy), 1e-5)
                    jx, jy = map(float, actual["jitter"].split(","))
                    jitters.append((jx, jy))
                    if render_size:
                        w, h = render_size
                        limit("jitter_error_px", math.hypot((float(camera["p20"]) - sx) * w / 2 - jx,
                                                           (sy - float(camera["p21"])) * h / 2 - jy), .005)
                    if "headScale" in actual:
                        for field in ("headX", "headY", "headScale", "p00", "p11"):
                            expected = float(camera[field])
                            limit("streamline_" + field, abs(float(actual[field]) - expected),
                                  6e-6 * max(1, abs(expected)))
                        if reset or previous:
                            prior_scale = float(camera["headScale"]) if reset else previous["scale"]
                            limit("previous_scale_error", abs(float(actual["previousHeadScale"]) - prior_scale), 1e-5)
                    history = event("DLSS history", number, eye)
                    handle = int(history["handle"], 16)
                    require(handle != 0 and history["twin"] == "1" and int(history["result"], 0) == 1,
                            "failed or unpaired DLSS evaluation")
                    require(not reset or history["reset"] == "1", "missing DLSS reset")
                    if previous and not reset:
                        require(previous["handles"][eye] == handle, "DLSS history changed eyes")
                        stats["dlss_resets_inside_sequence"] += int(history["reset"])
                    handles.append(handle)
                clocks.append(clock)
                cameras.append(camera)
            require(not dlss or handles[0] != handles[1], "shared DLSS history")
            if dlss:
                limit("streamline_jitter_skew", math.dist(*jitters), 1e-5)
            a, b = clocks
            limit("game_time_skew", abs(int(a["time"]) - int(b["time"])), 0)
            limit("right_game_delta", abs(float(b["dt"])), 1e-8)
            limit("other_time_skew", abs(int(a["other"]) - int(b["other"])), 0)
            limit("right_other_delta", abs(float(b["otherdt"])), 1e-8)
            require(int(b["sim"]) == int(a["sim"]) + int(float(a["dt"]) != 0), "left simulation step")
            if previous:
                require(int(a["sim"]) == previous["sim"], "right simulation step")
            times.append(int(a["time"]))

            a, b = cameras
            ca, cb = vec(a, "center"), vec(b, "center")
            oa, ob = vec(a, "origin"), vec(b, "origin")
            limit("center_drift", math.dist(ca, cb), 1e-5)
            midpoint = [(x + y) / 2 for x, y in zip(oa, ob)]
            tolerance = max(1e-5, max(map(abs, ca)) * 3e-7)
            target = ca
            if any("headX" in side or "headScale" in side for side in cameras):
                stats["window_pairs"] += 1
                for field in ("headX", "headY", "headScale", "convergence", "separation", "p11"):
                    limit(field + "_skew", abs(float(a[field]) - float(b[field])), 1e-6)
                for field in ("axisX", "up", "axis", "headCenter"):
                    limit(field + "_skew", math.dist(vec(a, field), vec(b, field)), 1e-5)
                target = vec(a, "headCenter")
                x, y, k = (float(a[field]) for field in ("headX", "headY", "headScale"))
                c, sep = float(a["convergence"]), float(a["separation"])
                p00, p11 = float(a["p00"]), float(a["p11"])
                if not (abs(x) <= .90001 and abs(y) <= .90001 and .5 <= k <= 1.5 and
                        0 < c < math.inf and -math.inf < p00 < 0 < p11 < math.inf):
                    raise ValueError("invalid window camera")
                # Both projection scales include the axial factor k. Undo it
                # to reconstruct the world translation at the glass plane.
                axes = [vec(a, name) for name in ("axisX", "up", "axis")]
                move = (x * c * k / p00, y * c * k / p11, (1 - k) * c)
                expected = [v + sum(t * axis[i] for t, axis in zip(move, axes)) for i, v in enumerate(ca)]
                limit("window_translation", math.dist(expected, target), tolerance)
                for sign, side, origin in ((-1, a, oa), (1, b, ob)):
                    shift = 0 if zero else sign * sep
                    limit("window_separation", abs(float(side["shift"]) - shift), 1e-6)
                    position = [v + shift * c * k / p00 * dx for v, dx in zip(target, axes[0])]
                    limit("window_eye_position", math.dist(origin, position), tolerance)
            limit("asymmetric_origin", math.dist(target, midpoint), tolerance)
            distance = math.dist(oa, ob)
            limit("baseline_error", abs(distance - 2 * abs(float(a["offset"]))), 2 * tolerance)
            require(distance <= tolerance if zero else distance > tolerance, "unexpected camera separation")
            for field in ("offset", "shift"):
                x, y = float(a[field]), float(b[field])
                limit(f"{field}_asymmetry", abs(x + y), 1e-6)
                require(max(abs(x), abs(y)) < 1e-7 if zero else x * y < 0, f"unexpected {field}")
            limit("projection_scale_drift", abs(float(a["p00"]) - float(b["p00"])), 1e-5)
            limit("horizontal_projection_error", abs(float(a["p20"]) - float(b["p20"]) -
                                                    float(a["shift"]) + float(b["shift"])), 1e-5)
            # Jitter can vary with renderer. Report it separately from the base transforms.
            maxima["vertical_jitter"] = max(maxima["vertical_jitter"], abs(float(a["p21"]) - float(b["p21"])))
            previous = dict(pair=current, l=l, r=r, serial=int(right["serial"]), swap=right["swap"],
                            sim=int(clocks[1]["sim"]),
                            handles=handles, scale=float(cameras[0].get("headScale", 1)))
            stats["complete"] += 1
        except (KeyError, ValueError, IndexError) as exc:
            require(False, f"missing or malformed record: {exc}")
            previous = None

    current = None
    if first is not None:
        require(ids and ids[0] == first, "missing first pair")
    if last is not None:
        require(ids and ids[-1] == last, "missing last pair")
    require(stats["complete"] >= minimum, "insufficient complete pairs")
    require(len(set(times)) > 1, "scene clock never advanced")
    require(stats["history_links"] >= 1, "no same-eye camera history retained")
    if dlss and stats["history_links"]:
        require(stats["dlss_resets_inside_sequence"] < 2 * stats["history_links"], "no DLSS history retained")
    return {"ok": not errors, "baseline": "zero" if zero else "stereo", "dlss_checked": dlss,
            "gpu_checked": gpu, "counts": dict(stats), "max": dict(maxima),
            "errors": dict(errors), "first_pair": examples}


def main():
    app = argparse.ArgumentParser(description=__doc__)
    app.add_argument("log")
    app.add_argument("--first", type=int, help="First completed pair ID, inclusive")
    app.add_argument("--last", type=int, help="Last completed pair ID, inclusive")
    app.add_argument("--minimum", type=int, default=10)
    app.add_argument("--zero", action="store_true", help="Expect paired cameras with a forced zero baseline")
    app.add_argument("--no-dlss", action="store_true", help="Skip DLSS history checks for native AA")
    app.add_argument("--gpu", action="store_true", help="Require matching readback markers for every eye")
    app.add_argument("--render-size", type=int, nargs=2, metavar=("W", "H"),
                     help="Check projection jitter against the fixed DLSS input dimensions")
    args = app.parse_args()
    if args.render_size and (min(args.render_size) < 1 or args.no_dlss):
        app.error("--render-size requires DLSS and positive dimensions")
    with open(args.log, errors="replace") as log:
        result = check(log, args.first, args.last, args.minimum, args.zero, not args.no_dlss, args.gpu,
                       args.render_size)
    print(json.dumps(result, indent=2))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
