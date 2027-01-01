#!/usr/bin/env python3
"""Compare outer, draw and simulation counters and inspect held game ticks."""

import argparse
from collections import Counter
import csv
import math
from typing import NamedTuple


def camera_samples(source):
    samples = {}
    for row in csv.DictReader(source):
        if row.get("v31") and row["event"] == "prepared" and row["slot"] == "0":
            samples[int(row["frame"])] = tuple(float(row[k]) for k in (
                "x", "y", "z", "rx", "ry", "rz", "zoom", "aspect"))
    return samples


class Report(NamedTuple):
    frames: int
    duplicates: int
    adjacent: int
    phases: Counter
    errors: Counter
    held: Counter
    longest: int


def analyze(source, cameras):
    frames = {}
    phases = Counter()
    duplicates = 0
    for row in csv.DictReader(source):
        if not row.get("other_time"):
            continue
        frame = int(row["frame"])
        phases[int(row["phase"])] += 1
        duplicates += frame in frames
        frames[frame] = row
    if not frames:
        raise SystemExit("No complete scheduler samples")

    errors = Counter()
    held = Counter()
    longest = run = pairs = 0
    for frame, row in sorted(frames.items()):
        for key in ("outer", "draw", "render"):
            errors[key] += int(row[key]) != frame
        dt = float(row["game_dt"])
        errors["copied delta"] += dt != float(row["context_dt"])
        previous = frames.get(frame - 1)
        if previous is None:
            run = 0
            continue
        # The outer loop advances the simulation counter after the job finishes.
        pairs += 1
        step = int(row["simulation"]) - int(previous["simulation"])
        errors["simulation advance"] += step != int(float(previous["game_dt"]) != 0)
        if dt != 0:
            run = 0
            continue
        run += 1
        longest = max(longest, run)
        held["zero delta"] += 1
        held["game clock stationary"] += row["game_time"] == previous["game_time"]
        held["other clock advanced"] += int(row["other_time"]) > int(previous["other_time"])
        if frame in cameras and frame - 1 in cameras:
            held["camera pairs"] += 1
            difference = math.dist(cameras[frame], cameras[frame - 1])
            held["camera changed"] += difference > 1e-5
    return Report(len(frames), duplicates, pairs, phases, errors, held, longest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scheduler", type=argparse.FileType("r"))
    parser.add_argument("camera", nargs="?", type=argparse.FileType("r"))
    args = parser.parse_args()
    report = analyze(args.scheduler, camera_samples(args.camera) if args.camera else {})
    print("frames", report.frames, "duplicates", report.duplicates, "adjacent", report.adjacent)
    print("phases", dict(report.phases))
    print("mismatches", dict(report.errors))
    print("held ticks", dict(report.held), "longest run", report.longest)
