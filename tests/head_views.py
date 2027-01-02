#!/usr/bin/env python3
"""Check depth-dependent motion in a stationary scene, left-first HSBS.

Compare neutral to one pure lateral/vertical move in mm, or zero for a
return to rest. Use a textured static region spanning multiple depths.
The search is independent of the expected motion. Moving characters,
camera sway, a depth discontinuity over most of the image or too few
distinct matches can invalidate this measurement. Inspect failures.
"""

import argparse
import json
import math
import sys

import numpy as np
from PIL import Image

import pair_views


def motion(a, b, pts, radius):
    # Find each patch in the new pose, allowing a little transverse sway.
    # Preserve peripheral reference points where nearby geometry is common.
    # Reject matches whose target patch would extend into padding.
    shifts = []
    width = a.shape[1]
    a, b = (np.pad(im, ((0, 0), (radius, radius)), mode="edge") for im in (a, b))
    pts = pts + [radius, 0]
    for y in range(-2, 3):
        dx, _, error, good, _ = pair_views.match(a, np.roll(b, -y, axis=0), pts, radius)
        dest = pts[:, 0] + dx - radius
        shifts.append(np.where((good > 0) & (dest >= 4) & (dest < width - 4), dx, np.nan))
        shifts.append(error)
    best = np.argmin(shifts[1::2], axis=0)
    return np.array(shifts[::2])[best, np.arange(len(pts))]


def check(neutral, moved, x_mm, y_mm=0., width=597., separation=.006, roi=None):
    h, w = neutral[0].shape
    if any(im.shape != (h, w) for im in (*neutral, *moved)):
        raise ValueError("capture dimensions differ")
    if x_mm and y_mm or not all(map(math.isfinite, (x_mm, y_mm, width, separation))) or min(width, separation) <= 0:
        raise ValueError("use a single lateral or vertical movement and positive geometry")
    # Stereo disparity (L-R) = width*separation*(C/Z-1). A common X shift
    # moves both views by -x_mm/(panel_width*separation) times disparity.
    # Projector aspect cancels Y pixel scale after restoring HSBS geometry.
    vertical = y_mm != 0
    expected = (y_mm if vertical else -x_mm) / (width * separation)
    # Work in square pixels at up to roughly 960 wide. Restore HSBS Y.
    step = max(1, w // 960)

    def reduce(image):
        return Image.fromarray(image).resize((w // step, h // (2 * step)), Image.Resampling.BOX)

    left, right, a, b = [np.asarray(reduce(im)) for im in (*neutral, *moved)]
    if roi:
        roi = [v // f for v, f in zip(roi, (step, 2 * step, step, 2 * step))]
    radius = max(10, left.shape[1] // 24)
    points = pair_views.textured(right, pair_views.grid(right.shape, radius, roi), 4)
    dx, _, _, ok, _ = pair_views.match(right, left, points, radius)
    mates = points + np.column_stack((dx, np.zeros(len(dx)))).astype(int)
    search = min((left.shape[0 if vertical else 1] - 10) // 3, left.shape[1] // 5)
    keep = ok.astype(bool)
    for pts in (points, mates):
        keep &= (pts[:, 0] >= radius + 4) & (pts[:, 0] < left.shape[1] - radius - 4)
        keep &= (pts[:, 1] >= 12) & (pts[:, 1] < left.shape[0] - 12)
    indices = np.flatnonzero(keep)
    back, _, _, ok, _ = pair_views.match(left, right, mates[indices], radius)
    indices = indices[(np.abs(back + dx[indices]) <= 1) & ok.astype(bool)]
    # Constrain compute and ensure identical reference points in both eyes.
    indices = indices[::max(1, math.ceil(len(indices) / 600))]
    results = []
    for src, dst, pts in ((left, a, mates[indices]), (right, b, points[indices])):
        if vertical:
            src, dst, pts = src.T, dst.T, pts[:, ::-1]
        results.append(motion(src, dst, pts, search))
    both = np.all(np.isfinite(results), axis=0)
    shifts, disparities = np.array(results)[:, both], dx[indices][both]
    if len(disparities) < 20:
        raise ValueError(f"insufficient shared temporal matches ({len(disparities)})")
    # Equal-sized outer deciles avoid one wall dominating both groups
    # through many identical integer disparities near screen depth.
    order = np.argsort(disparities, kind="stable")
    n = max(10, len(order) // 10)
    groups = [order[:n], order[-n:]]
    d = np.array([np.median(disparities[which]) for which in groups])
    if d[1] - d[0] < 3:
        raise ValueError("insufficient disparity range for parallax")
    travel = np.array([np.median(shifts[:, which], axis=1) for which in groups])
    slopes = (travel[1] - travel[0]) / (d[1] - d[0])
    mismatch = float(np.median(abs(shifts[0] - shifts[1])))
    # Allow integer stereo quantization. A flat pan has zero slope.
    valid = (np.all(abs(slopes - expected) <= max(.5, abs(expected) * .25)) and mismatch <= 1.5
             and (expected != 0 or np.all(abs(travel) <= 3)))
    return dict(ok=bool(valid), matches=len(disparities), per_group=n, width=left.shape[1], disparity=d.tolist(),
                travel_left_right=travel.tolist(), expected=expected, slopes=slopes.tolist(),
                median_eye_difference=mismatch)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("neutral")
    parser.add_argument("moved")
    parser.add_argument("--x-mm", type=float, default=0)
    parser.add_argument("--y-mm", type=float, default=0)
    parser.add_argument("--width", type=float, default=597, help="Panel width in mm")
    parser.add_argument("--separation", type=float, default=.006)
    parser.add_argument("--roi", type=int, nargs=4, metavar=("X", "Y", "W", "H"), help="Packed eye pixels")
    args = parser.parse_args()
    try:
        result = check(pair_views.load(args.neutral), pair_views.load(args.moved), args.x_mm, args.y_mm,
                       args.width, args.separation, args.roi)
    except (OSError, ValueError) as exc:
        result = {"ok": False, "error": str(exc)}
    print(json.dumps(result, indent=2))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
