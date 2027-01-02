#!/usr/bin/env python3
"""Rank local SDR half-SBS Sight frames for manual inspection.

For each zero-based frame index, score the strongest 20x20 patch by mean
luma excess beyond a 15-level tolerance on a 0–255 scale. L>30 and R>30
count pixels exceeding 30 levels across the review area. The reported eye
contains unmatched detail. Check both views for missing or duplicated
objects. Occlusion, reflections and large disparities can also rank highly.
Scores are review cues and never determine pass or fail.
"""

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image

from mfg_output import luminance


# Compare at one common 16:9 scale. At default separation the far plane is
# about -6 px. Allow ~1% far and ~2% near disparity, with 2 px vertical slack.
SIZE = (960, 540)
FAR, NEAR, VERTICAL = 10, 21, 2


def excess(source, other, before, after):
    """Luma outside the entire opposite-eye neighborhood's min/max range."""
    # With both signs, one maximum filter finds both bright and dark outliers.
    # Use only complete windows, so a match can never wrap across an edge.
    limits = np.stack((other, -other))
    for axis, size in ((1, 2 * VERTICAL + 1), (2, before + after + 1)):
        limits = np.lib.stride_tricks.sliding_window_view(limits, size, axis=axis).max(-1)
    out = np.zeros_like(source)
    interior = np.s_[VERTICAL:-VERTICAL, before:-after]
    patch = source[interior]
    out[interior] = np.maximum(patch - limits[0], -patch - limits[1])
    return np.maximum(out, 0)


def inspect(eyes, box=None):
    """Find the strongest 20×20 patch in either view, sampled every 5 px."""
    left, right = (np.asarray(Image.fromarray(a).resize(SIZE, Image.Resampling.BOX),
                              dtype=np.float32) for a in eyes)
    # Disparity is x_left - x_right, so the search reverses for the other eye.
    diff = np.stack((excess(left, right, NEAR, FAR), excess(right, left, FAR, NEAR)))
    # Restrict ranking after the comparison. A counterpart can be outside the box.
    tile, step = 20, 5
    x, y, w, h = box if box is not None else (0, 0, *SIZE)
    if min(x, y) < 0 or min(w, h) < tile or x + w > SIZE[0] or y + h > SIZE[1]:
        raise ValueError("review box must fit inside 960x540 and contain at least 20x20 pixels")
    diff = diff[:, y:y+h, x:x+w]
    # On the SDR 0..255 scale ignore small (<6%) brightness changes in the
    # score. Also count pixels exceeding twice that tolerance in each eye.
    tolerance = 15
    counts = (diff > 2 * tolerance).sum(axis=(1, 2))
    values = np.maximum(diff - tolerance, 0)
    prefix = np.pad(values.cumsum(1, dtype=np.float64).cumsum(2), ((0, 0), (1, 0), (1, 0)))
    prefix = prefix[:, ::step, ::step]
    k = tile // step
    sums = prefix[:, k:, k:] + prefix[:, :-k, :-k] - prefix[:, :-k, k:] - prefix[:, k:, :-k]
    eye, row, col = np.unravel_index(sums.argmax(), sums.shape)
    score = sums[eye, row, col] / tile**2
    point = ("LR"[eye], x + col * step + tile // 2, y + row * step + tile // 2) if score > 0 else None
    return score, counts, point


def rank(folder, swap=False, box=None):
    # Stream one frame at a time. Image review needs neither the Sight ring
    # nor a timestamp match to a game trace.
    indices = [p for p in folder.glob("burst-*.json") if p.stem.count("-") == 1]
    if len(indices) != 1:
        raise ValueError(f"expected one Sight burst in {folder}")
    index = indices[0]
    frames = json.loads(index.read_text())["frames"]
    if not 1 <= frames <= 16:
        raise ValueError(f"unexpected Sight frame count {frames}")
    rows = []
    for n in range(frames):
        stem = folder / f"{index.stem}-{n}"
        meta = json.loads(stem.with_suffix(".json").read_text())
        eyes = luminance(stem.with_suffix(".raw"), meta)
        rows.append((n, *inspect(eyes[::-1] if swap else eyes, box)))
    return sorted(rows, key=lambda row: row[1], reverse=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, nargs="+", help="directory containing one Sight burst")
    parser.add_argument("--swap", action="store_true", help="right eye is packed first")
    parser.add_argument("--box", nargs=4, type=int, metavar=("X", "Y", "W", "H"),
                        help="restrict scoring to a rectangle in 960x540 eye coordinates")
    args = parser.parse_args()
    for folder in args.folder:
        try:
            rows = rank(folder, args.swap, args.box)
        except (ValueError, OSError, KeyError) as error:
            parser.error(str(error))
        print(folder)
        print("index    score  L>30  R>30  eye x y (20x20 center at 960x540 per eye)")
        for n, score, (left, right), point in rows:
            print(f"{n:5} {score:8.4g} {left:5} {right:5}", *(point or ("-",)))


if __name__ == "__main__":
    main()
