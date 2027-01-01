#!/usr/bin/env python3
"""Find the render phase containing a single camera pulse in a stationary burst."""

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re

import numpy as np


def channels(path):
    _, serial, width, height, fmt = path.stem.split("-")
    w, h = int(width), int(height)
    if w % 64 or path.stat().st_size != w * h * 4 or fmt not in {"24", "28"}:
        raise ValueError(f"Expected tightly packed SDR, got {path}")
    rgb = np.memmap(path, "<u4", mode="r", shape=(h, w))
    # Packed G8/G10, subsampled vertically to reduce memory consumption.
    green = (rgb[::4] >> (12 if fmt == "24" else 8)).astype(np.uint8)
    return int(serial), np.hsplit(green, 2)


def check(text, paths):
    serials = {}
    for line in text.splitlines():
        if "stereo: camera serial=" in line:
            frame = dict(re.findall(r"(\w+)=([\w-]+)", line))
            serials[int(frame["serial"])] = frame
    samples = {}
    for path in paths:
        serial, eyes = channels(path)
        frame = serials[serial]
        if frame["action"] == "flat":
            raise ValueError(f"Unexpected flat frame {serial}")
        for i, side in enumerate(("left", "right")):
            samples[int(frame[side])] = eyes[i ^ int(frame["swap"])]
    numbers = sorted(samples)
    if len(numbers) < 8 or numbers[-1] - numbers[0] + 1 != len(numbers):
        raise ValueError("Expected at least four consecutive complete render pairs")
    # With a pulse on one of four renders, three of the four should agree.
    # Group by actual engine frame number, independent of flip parity.
    base = np.median(np.stack(list(samples.values())), axis=0).astype(np.int16)
    bins = defaultdict(list)
    for number in numbers:
        error = float(np.mean(abs(samples[number] - base)))
        bins[number % 4].append(error)
    score = {i: round(float(np.median(bins[i])), 4) for i in range(4)}
    phase = max(score, key=score.get)
    runner = sorted(score.values())[-2]
    confidence = round(score[phase] / max(.001, runner), 3)
    return {"first": numbers[0], "last": numbers[-1], "mean_absolute_error": score,
            "strongest_phase": phase, "expected_phase": 1, "peak_ratio": confidence}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("captures", type=Path, nargs="+")
    args = p.parse_args()
    result = check(args.log.read_text(errors="replace"), args.captures)
    print(json.dumps(result))
    raise SystemExit(result["strongest_phase"] != 1 or result["peak_ratio"] < 1.5)
