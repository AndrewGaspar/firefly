#!/usr/bin/env python3
"""Validate a contiguous steady-state interval of generated and real stereo Presents."""

import argparse
from collections import defaultdict
import json
import re
import sys

import numpy as np


EVENT = re.compile(r"MFG (generated|real|evaluate) (.*)")
NEURAL = re.compile(r"(DLSS-NR evaluation|NR real) (.*)")


def parse(lines, neural=False):
    by_pair = defaultdict(list)
    for line in lines:
        event = EVENT.search(line) or (neural and NEURAL.search(line))
        if event:
            name, payload = event.groups()
            fields = dict(re.findall(r"(\w+)=([^\s]+)", payload))
            by_pair[int(fields["pair"])].append((name, fields))
    return by_pair


def pacing(delta_ms):
    """Distribution at the measured API boundary, not monitor scan-out."""
    dt = np.asarray(delta_ms, dtype=float)
    if not dt.size or np.any(dt <= 0):
        raise ValueError("missing or non-increasing presentation times")
    nominal = np.mean(dt)
    return {"intervals": len(dt), "fps": round(1000 / float(nominal), 2),
            "p05_50_95_99_max_ms": np.percentile(dt, [5, 50, 95, 99, 100]).round(3).tolist(),
            "under_half_mean": int((dt < nominal / 2).sum()), "over_twice_mean": int((dt > nominal * 2).sum())}


def check(events, first, last, mult, neural=False):
    if first >= last:
        raise ValueError("two or more consecutive real pairs required")
    if not 1 <= mult <= 6 or (mult == 1 and not neural):
        raise ValueError("1x is for standalone neural rendering")
    handles, times, real, started = {}, [], [], []
    views = {}
    freq = None
    count = mult - 1
    for pair in range(first, last + 1):
        group = events.get(pair, [])
        if neural:
            # Enhance each source view *once*, upstream of interpolation.
            # The two real markers describe one physical flip, even when
            # delivery of that flip overlaps rendering the next left eye.
            if (len(group) < 3 or group[-1][0] != "NR real"
                    or [name for name, _ in group[:2]] != ["DLSS-NR evaluation"] * 2):
                raise ValueError(f"pair {pair}: missing or unordered neural events")
            for eye, (_, row) in enumerate(group[:2]):
                handle = int(row["handle"], 16)
                if int(row["eye"]) != eye or int(row["result"], 0) != 1 or int(row["reset"]):
                    raise ValueError(f"pair {pair}: failed, reset or reordered neural views")
                if not handle or views.setdefault(eye, handle) != handle or views.get(1 - eye) == handle:
                    raise ValueError(f"pair {pair}: invalid or shared neural history")
            marker = group[-1][1]
            group = group[2:-1]
            if mult == 1:
                group = [*group, ("real", marker)]
            elif not group or group[-1] != ("real", marker):
                raise ValueError(f"pair {pair}: neural and generated output disagree on real flip")
        expected = ["evaluate"] * (2 * count) + ["generated"] * count + ["real"]
        if [name for name, _ in group] != expected:
            raise ValueError(f"pair {pair}: missing or unordered generation events")
        for i, (name, row) in enumerate(group):
            if name != "real" and (int(row["count"]) != count or int(row["index"]) != 1 + i % count):
                raise ValueError(f"pair {pair}: unexpected {name} index or count")
            if name == "evaluate":
                eye, handle = int(row["eye"]), int(row["handle"], 16)
                if eye != i // count or int(row["result"], 0) != 1 or int(row["reset"]):
                    raise ValueError(f"pair {pair}: failed, reset or reordered per-eye generation")
                if not handle or handles.setdefault(eye, handle) != handle or handles.get(1 - eye) == handle:
                    raise ValueError(f"pair {pair}: invalid or shared generation history")
                if handle in views.values():
                    raise ValueError(f"pair {pair}: generation reuses a neural handle")
            else:
                if int(row["result"], 0):
                    raise ValueError(f"pair {pair}: failed {name} Present")
                times.append(int(row["qpc"]))
                if "start" in row:
                    started.append(int(row["start"]))
                if name == "real":
                    real.append(times[-1])
                    frequency = int(row["frequency"])
                    if frequency <= 0 or (freq is not None and freq != frequency):
                        raise ValueError("invalid QPC frequency")
                    freq = frequency
    elapsed = np.diff(times) * (1000 / freq)
    # A single average can hide ~20 ms between groups followed by several
    # immediate flips. Compare from previous real through each generated
    # slot to the final real. The first group lacks a previous timestamp.
    slots = elapsed[mult - 1:].reshape(-1, mult)
    result = {"pairs": len(real), "generated": count * len(real), "multiplier": mult,
              "base": pacing(np.diff(real) * (1000 / freq)), "output": pacing(elapsed),
              "slot_median_ms": np.median(slots, axis=0).round(3).tolist()}
    if neural:
        result["neural_evaluations"] = 2 * len(real)
    if started:
        if len(started) != len(times) or np.any(np.array(started) > times):
            raise ValueError("invalid Present entry timestamps")
        result["entry"] = pacing(np.diff(started) * (1000 / freq))
        blocked = (np.array(times) - started) * (1000 / freq)
        result["blocked_p50_p95_ms"] = np.percentile(blocked, [50, 95]).round(3).tolist()
    return result


def simulation(lines, events, first, last):
    """Compare held-eye clock deltas with elapsed Present time in steady play."""
    clocks = defaultdict(dict)
    for line in lines:
        if "pair-clock " not in line:
            continue
        row = dict(re.findall(r"(\w+)=([^\s]+)", line))
        pair, eye = int(row["pair"]), int(row["eye"])
        if first <= pair <= last:
            if eye not in (0, 1) or eye in clocks[pair] or int(row["valid"]) != 1:
                raise ValueError(f"pair {pair}: duplicate or invalid eye clock")
            clocks[pair][eye] = row
    game, reference = [], []
    for pair in range(first, last + 1):
        if len(clocks[pair]) != 2:
            raise ValueError(f"pair {pair}: both clocks required")
        left, right = clocks[pair][0], clocks[pair][1]
        if (left["time"] != right["time"] or left["other"] != right["other"]
                or float(right["dt"]) or float(right["otherdt"])):
            raise ValueError(f"pair {pair}: right eye advanced the clock")
        if pair != first:
            game.append(float(left["dt"]) * 1000)
            reference.append(float(left["otherdt"]) * 1000)
    start, end = events[first][-1][1], events[last][-1][1]
    elapsed = (int(end["qpc"]) - int(start["qpc"])) * (1000 / int(start["frequency"]))
    # Pauses and time scaling may legitimately affect the game delta. Use
    # the unscaled reference to distinguish them from a timing regression.
    return {"wall_ms": round(elapsed, 2), "game_ms": round(sum(game), 2),
            "reference_ms": round(sum(reference), 2),
            "game_p05_p50_p95_ms": np.percentile(game, [5, 50, 95]).round(3).tolist()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log")
    parser.add_argument("--first", required=True, type=int)
    parser.add_argument("--last", required=True, type=int)
    parser.add_argument("--multiplier", required=True, type=int, choices=range(1, 7))
    parser.add_argument("--neural", action="store_true", help="verify per-eye neural output (1x without MFG)")
    parser.add_argument("--simulation", action="store_true", help="also verify the held simulation clock")
    args = parser.parse_args()
    with open(args.log, errors="replace") as fh:
        events = parse(fh, args.neural)
    result = check(events, args.first, args.last, args.multiplier, args.neural)
    if args.simulation:
        with open(args.log, errors="replace") as fh:
            result["simulation"] = simulation(fh, events, args.first, args.last)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError) as exc:
        sys.exit(f"Invalid trace: {exc}")
