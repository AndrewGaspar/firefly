#!/usr/bin/env python3
"""Verify an isolated mixed-resolution stereo pair is never shown or interpolated."""

import argparse
import json
import re
import sys


def check(lines, held=False):
    changes, output, fg = {}, {}, set()
    for line in lines:
        event = re.search(r"(pair-size-change|stereo: camera|MFG (?:real|generated|evaluate)) (.*)", line)
        if not event:
            continue
        kind, payload = event.groups()
        fields = dict(re.findall(r"(\w+)=([^\s]+)", payload))
        if "pair" not in fields:
            continue
        pair = int(fields["pair"])
        # Boot screens and mono output have no assigned camera frame.
        if kind == "stereo: camera" and pair == 0:
            continue
        if kind.startswith("MFG"):
            fg.add(pair)
            continue
        frame = int(fields["frame"])
        table = changes if kind == "pair-size-change" else output
        if frame in table:
            raise ValueError(f"duplicate {kind} for frame {frame}")
        table[frame] = fields
    if not changes:
        raise ValueError("no size transition recorded")
    verified = []
    for frame, change in changes.items():
        pair = int(change["pair"])
        if pair in fg:
            raise ValueError(f"pair {pair}: generation advanced")
        # Elide one right-eye completion. The preceding left and following
        # left are also repeats, with exactly the same displayed pair.
        for j in range(-2, 3):
            row = output.get(frame+j)
            if not row:
                raise ValueError(f"pair {pair}: missing frame {frame+j}")
            if (int(row["pair"]) != pair + (j + 1) // 2 or int(row["eye"]) != (j+1) % 2 or
                    int(row["serial"]) != int(output[frame-2]["serial"]) + j + 2):
                raise ValueError(f"pair {pair}: discontinuous presentation")
            repeat = abs(j) != 2
            last = frame + 2 if j == 2 else frame - 2
            swap = row["requested"] if j == 2 else output[frame-2]["requested"]
            if (row["action"] != ("repeat" if repeat else "pair") or row["swap"] != swap or
                    (int(row["left"]), int(row["right"])) != (last-1, last) or
                    int(row["held"]) != int(repeat and held)):
                raise ValueError(f"pair {pair}: wrong output at {frame+j}")
        verified.append(pair)
    return verified


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log")
    parser.add_argument("--held", action="store_true", help="virtualized swapchain, no repeat flips")
    args = parser.parse_args()
    with open(args.log, errors="replace") as f:
        try:
            print(json.dumps({"suppressed_pairs": check(f, args.held)}))
        except (ValueError, KeyError) as exc:
            sys.exit(f"Invalid transition: {exc}")
