#!/usr/bin/env python3
"""Compare consecutive final back buffers with the presenter's camera trace."""
import argparse
import json
from pathlib import Path
import re


def verify(trace, captures):
    frames = {}
    for line in trace.splitlines():
        if "stereo: camera serial=" in line:
            row = dict(re.findall(r"(\w+)=([\w-]+)", line))
            frames[int(row["serial"])] = row
    shots = {}
    for path in captures:
        _, serial, w, h, fmt = path.stem.split("-")
        if int(fmt) not in (24, 28):
            raise ValueError("Only SDR R10G10B10A2 and RGBA8 captures are supported")
        if int(w) % 64 or int(w) * int(h) * 4 != path.stat().st_size:
            raise ValueError(f"Unexpected row pitch or file size for {path}")
        shots[int(serial)] = path

    repeated = changed = 0
    events, failures = [], []
    previous = None
    for serial, path in sorted(shots.items()):
        f = frames[serial]
        data = path.read_bytes()
        action = f["action"]
        if action == "flat":
            failures.append([serial, "flat frame"])
        if previous and serial == previous[0] + 1:
            same = data == previous[1]
            if action == "repeat":
                if not same:
                    failures.append([serial, "repeat differs"])
                else:
                    repeated += 1
            elif action == "pair" and not same:
                changed += 1
        previous = serial, data
        events.append([serial, action, int(f["left"]), int(f["right"])])
    return {"events": events, "exact_repeats": repeated, "changed_pairs": changed,
            "failures": failures}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("captures", type=Path, nargs="+")
    args = p.parse_args()
    result = verify(args.log.read_text(errors="replace"), args.captures)
    print(json.dumps(result))
    raise SystemExit(bool(result["failures"] or not result["exact_repeats"]))
