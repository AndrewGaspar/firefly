#!/usr/bin/env python3
"""Validate a contiguous steady-state interval of generated and real stereo Presents."""

import argparse
from collections import defaultdict
import json
import re
import sys

import numpy as np


EVENT = re.compile(r"MFG (generated|real|evaluate) (.*)")


def parse(lines):
    by_pair = defaultdict(list)
    for line in lines:
        event = EVENT.search(line)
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


def check(events, first, last, mult):
    if first >= last:
        raise ValueError("two or more consecutive real pairs required")
    handles, times, real = {}, [], []
    freq = None
    count = mult - 1
    for pair in range(first, last + 1):
        group = events.get(pair, [])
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
            else:
                if int(row["result"], 0):
                    raise ValueError(f"pair {pair}: failed {name} Present")
                times.append(int(row["qpc"]))
                if name == "real":
                    real.append(times[-1])
                    frequency = int(row["frequency"])
                    if frequency <= 0 or (freq is not None and freq != frequency):
                        raise ValueError("invalid QPC frequency")
                    freq = frequency
    return {"pairs": len(real), "generated": count * len(real), "multiplier": mult,
            "base": pacing(np.diff(real) * (1000 / freq)),
            "output": pacing(np.diff(times) * (1000 / freq))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log")
    parser.add_argument("--first", required=True, type=int)
    parser.add_argument("--last", required=True, type=int)
    parser.add_argument("--multiplier", required=True, type=int, choices=range(2, 7))
    args = parser.parse_args()
    with open(args.log, errors="replace") as fh:
        events = parse(fh)
    print(json.dumps(check(events, args.first, args.last, args.multiplier), indent=2))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError) as exc:
        sys.exit(f"Invalid trace: {exc}")
