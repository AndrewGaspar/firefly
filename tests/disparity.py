#!/usr/bin/env python3
"""Estimate disparity of a half-SBS Quiver lab screenshot. Requires Pillow and NumPy."""

import argparse
import json

import numpy as np
from PIL import Image


def measure(left, right, radius):
    """Compare a grid of textured patches. Positive is in front of the screen."""
    h, w = right.shape
    block = max(12, w // 48)
    stride = max(block, h // 24)
    for y in range(0, h - block + 1, stride):
        band = np.lib.stride_tricks.sliding_window_view(left[y:y + block], block, axis=1)
        for x in range(radius, w - block - radius + 1, stride):
            patch = right[y:y + block, x:x + block]
            if patch.std() < 3:
                continue
            candidates = band[:, x - radius:x + radius + 1]
            error = np.mean((candidates - patch[:, None, :]) ** 2, axis=(0, 2))
            i = np.argmin(error)
            if i == 0 or i == 2 * radius or error[i] >= 0.35 * np.median(error):
                continue
            # Interpolate the minimum to distinguish small shifts from a
            # duplicated menu or flat video frame.
            a, b, c = error[i - 1:i + 2]
            subpixel = 0.5 * (a - c) / max(1e-6, a + c - 2 * b)
            yield i - radius + subpixel


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--radius", type=int, help="Maximum shift to search in packed pixels")
    args = parser.parse_args()
    frame = np.asarray(Image.open(args.image).convert("L"), dtype=np.float32)
    h, total = frame.shape
    if total % 2:
        parser.error("Expected an even width")
    left, right = np.hsplit(frame, 2)
    w = total // 2
    radius = args.radius if args.radius is not None else max(4, round(w * 0.05))
    if radius < 2 or radius * 2 >= w:
        parser.error("Invalid search radius")
    shifts = list(measure(left, right, radius))
    report = {"eye_width": w, "height": h, "matches": len(shifts)}
    if shifts:
        p = np.percentile(shifts, [5, 50, 95])
        report["p05_p50_p95_px"] = p.round(3).tolist()
        report["p05_p50_p95_percent"] = (100 * p / w).round(3).tolist()
    print(json.dumps(report))


if __name__ == "__main__":
    main()
