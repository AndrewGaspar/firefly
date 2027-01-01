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


def check(lines, first=None, last=None, minimum=10, zero=False, dlss=True, gpu=False):
    frames, presents = parse(lines)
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
                    limit("streamline_projection_error", math.hypot(px - float(camera["shift"]), py), 1e-5)
                    jx, jy = map(float, actual["jitter"].split(","))
                    jitters.append((jx, jy))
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
            limit("asymmetric_origin", math.dist(ca, midpoint), tolerance)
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
                            handles=handles)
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
    args = app.parse_args()
    with open(args.log, errors="replace") as log:
        result = check(log, args.first, args.last, args.minimum, args.zero, not args.no_dlss, args.gpu)
    print(json.dumps(result, indent=2))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
