#!/usr/bin/env python3
"""Check camera far planes through Part I's office cut or Part II's Prologue."""

import argparse
from collections import defaultdict
import json
import math
import re
import sys

from pair_trace import vec


def check(lines, first=0, *, prologue=False):
    if prologue:
        sequence = (24000, 10, 1500, 20000, 4800, 24000)
        # Allow the city pause and loading screen to vary independently.
        bounds = {10: (18, 40), 1500: (1, 90), 20000: (0.5, 120), 4800: (8, 22)}
        scene, final = "guitar", "horseback"
    else:
        sequence = (5000, 30, 100, 5000)
        bounds = {30: (2, 12), 100: (12, 50)}
        scene, final = "office", "car"
    # Use the proxy's millisecond clock. Ignore unrelated draws and join by
    # pair ID, since camera workers need not log the eyes on adjacent lines.
    pairs = defaultdict(list)
    for line in lines:
        prefix, marker, body = line.partition("] pair-camera ")
        if not marker:
            continue
        row = dict(re.findall(r"(\w+)=(\S+)", body))
        pair = int(row["pair"])
        if pair >= first:
            row["ms"] = int(prefix.split()[0].lstrip("["))
            pairs[pair].append(row)

    # A cut can invalidate a pair after the left camera was logged. Do not
    # combine that eye with the right eye of the replacement pair.
    ids = sorted(p for p, rows in pairs.items() if len(rows) >= 2)
    start = next((i for i, p in enumerate(ids)
                  if any(float(r["far"]) == sequence[1] for r in pairs[p])), None)
    if start is None:
        raise ValueError(f"no matched {scene} camera at far={sequence[1]} (enable QUIVER_PAIR_TRACE=1)")
    if start < 10:
        raise ValueError(f"need ten stereo pairs at far={sequence[0]} before the {scene} cut")

    stages = []
    previous = None
    skipped = 0
    for pair in ids[start - 10:]:
        rows = sorted(pairs[pair], key=lambda r: int(r["eye"]))
        if [r["eye"] for r in rows] != ["0", "1"]:
            raise ValueError(f"pair {pair}: expected exactly one camera per eye")
        left, right = rows
        frame, ms, far = int(left["frame"]), left["ms"], float(left["far"])
        a, b = float(left["offset"]), float(right["offset"])
        if (int(right["frame"]) != frame + 1 or abs(right["ms"] - ms) > 1000 or
                right["reset"] != left["reset"] or float(right["far"]) != far or
                vec(left, "center") != vec(right, "center") or
                vec(left, "origin") == vec(right, "origin") or
                not math.isfinite(a) or a == 0 or a != -b):
            raise ValueError(f"pair {pair}: mismatched stereo cameras or far planes")
        if previous:
            p, f, t = previous
            gap = pair - p
            if not (0 <= ms - t <= 1000 and (
                    (gap == 1 and frame == f + 2) or
                    (gap == 2 and 3 <= frame - f <= 4 and left["reset"] == "1"))):
                raise ValueError(f"pair {pair}: discontinuity after pair {p}")
            skipped += gap - 1
        previous = pair, frame, ms

        if not stages or far != stages[-1]["far"]:
            if len(stages) == len(sequence):
                raise ValueError(f"pair {pair}: {final} stereo did not sustain far={sequence[-1]}")
            expected = sequence[len(stages)]
            if far != expected:
                raise ValueError(f"pair {pair}: expected far={expected}, observed {far:g}")
            if stages and stages[-1]["far"] in bounds:
                prior = stages[-1]
                seconds = (ms - prior["start_ms"]) / 1000
                low, high = bounds[prior["far"]]
                if not low <= seconds <= high or prior["pairs"] < 10:
                    raise ValueError(f"pair {pair}: far={prior['far']} lasted {seconds:g}s "
                                     f"({prior['pairs']} pairs), expected {low}–{high}s and ≥10 pairs")
                prior["seconds"] = seconds
            stages.append(dict(far=expected, first=pair, start_ms=ms, pairs=0))
        stage = stages[-1]
        stage["pairs"] += 1
        if far in bounds and ms - stage["start_ms"] > bounds[far][1] * 1000:
            raise ValueError(f"pair {pair}: stuck at far={far:g} since pair {stage['first']}, "
                             f"expected far={sequence[len(stages)]} within {bounds[far][1]}s")
        if len(stages) == len(sequence) and stage["pairs"] >= 10 and ms - stage["start_ms"] >= 500:
            return dict(stages=stages, last=pair, skipped=skipped)
    raise ValueError(f"trace ended before sustained {final} stereo, last far={stages[-1]['far']}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log")
    parser.add_argument("--prologue", action="store_true", help="check Part II's skipped city cinematic")
    parser.add_argument("--first", type=int, default=0, help="ignore pair IDs before this attempt")
    args = parser.parse_args()
    try:
        with open(args.log, errors="replace") as stream:
            print(json.dumps(check(stream, args.first, prologue=args.prologue)))
    except (ValueError, KeyError, OSError) as error:
        sys.exit(f"Invalid {'Prologue' if args.prologue else 'office cut'}: {error}")
