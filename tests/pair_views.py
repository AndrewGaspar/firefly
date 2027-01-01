#!/usr/bin/env python3
"""Quantify rectified eye differences, disocclusions and motion in lossless SBS captures."""

import argparse
import json
import sys

import numpy as np
from PIL import Image


def load(path):
    with Image.open(path) as image:
        if image.width % 2:
            raise ValueError(f"odd SBS width: {path}")
        return tuple(np.hsplit(np.asarray(image.convert("L"), dtype=np.float32), 2))


def grid(shape, radius, roi=None, dense=False):
    h, w = shape
    x, y, rw, rh = roi or (0, 0, w, h)
    if x < 0 or y < 0 or rw <= 0 or rh <= 0 or x + rw > w or y + rh > h:
        raise ValueError("region must fit one packed eye")
    # Cover sub-object details but bound the cost on 4K screenshots.
    dx = max(1 if dense else 3, rw // (320 if dense else 56))
    dy = max(1 if dense else 3, rh // (144 if dense else 32))
    xs = np.arange(max(x, radius + 4), min(x + rw, w - radius - 4), dx)
    ys = np.arange(max(y, 9), min(y + rh, h - 9), dy)
    return np.column_stack([a.ravel() for a in np.meshgrid(xs, ys)])


def patches(image, points):
    """7×9 patches sampled at alternate rows because half-SBS compresses X."""
    rows = points[:, 1, None, None] + np.arange(-4, 5, 2)[None, :, None]
    cols = points[:, 0, None, None] + np.arange(-3, 4)[None, None, :]
    return image[rows, cols]


def match(src, dest, pts, radius):
    """Return dx, dy, relative residual and separate X and Y confidence flags."""
    n = len(pts)
    result = np.empty((n, 5))
    offsets = np.arange(-radius, radius + 1)
    for start in range(0, n, 128):
        p = pts[start:start + 128]
        ref = patches(src, p)
        texture = ref.std((1, 2)).clip(min=1)
        targets = p[:, None, :] + np.stack([offsets, np.zeros_like(offsets)], axis=-1)
        candidates = patches(dest, targets.reshape(-1, 2)).reshape(len(p), len(offsets), -1)
        residual = np.sqrt(np.mean((candidates - ref.reshape(len(p), 1, -1)) ** 2, axis=-1))
        idx = residual.argmin(1)
        rows = np.arange(len(p))
        best = residual[rows, idx]
        dx = offsets[idx]
        second = np.min(np.where(abs(dx[:, None] - offsets) > 2, residual, np.inf), axis=1)
        # Require an isolated minimum away from either search boundary.
        reliable = (abs(dx) < radius) & (best < 0.58 * second) & (best < 0.68 * texture)
        shifts = np.arange(-4, 5)
        loc = p[:, None, :] + np.stack(np.broadcast_arrays(dx[:, None], shifts), axis=-1)
        candidates = patches(dest, loc.reshape(-1, 2)).reshape(len(p), len(shifts), -1)
        # A strong vertical edge can locate X accurately but says little
        # about Y. Require a distinct minimum outside a one-row tolerance.
        v_error = np.mean((candidates - ref.reshape(len(p), 1, -1)) ** 2, axis=-1)
        dy = shifts[v_error.argmin(1)]
        runner_up = np.where(abs(shifts - dy[:, None]) > 1, v_error, np.inf).min(axis=1)
        reliable_y = 2 * v_error.min(axis=1) < runner_up
        result[start:start + len(p)] = np.column_stack([dx, dy, best / texture, reliable, reliable_y])
    return result.T


def textured(image, points, threshold):
    data = patches(image, points)
    return points[(data.std((1, 2)) >= threshold) &
                  (np.mean(abs(np.diff(data, axis=2)), axis=(1, 2)) >= threshold / 4)]


def disparity(pair, radius, roi=None):
    left, right = pair
    pts = textured(right, grid(right.shape, radius, roi), 5)
    dx, dy, _, good, good_y = match(right, left, pts, radius)
    mask = good.astype(bool)
    # Reciprocal matching rejects a high-contrast occluder matching a similar
    # edge in the other view. Leave a full search margin for the reverse pass.
    back = pts + np.column_stack([dx, np.zeros_like(dx)]).astype(int)
    mask &= (back[:, 0] > radius + 3) & (back[:, 0] < right.shape[1] - radius - 4)
    idx = np.flatnonzero(mask)
    reverse, _, _, reliable, _ = match(left, right, back[mask], radius)
    mask[idx] &= (abs(reverse + dx[idx]) <= 1) & reliable.astype(bool)
    info = {"textured": len(pts), "matches": int(mask.sum())}
    vertical = mask & good_y.astype(bool)
    info["vertical_matches"] = int(vertical.sum())
    if mask.any():
        info["dx_p05_50_95"] = np.percentile(dx[mask], [5, 50, 95]).tolist()
        info["abs_dx_p95"] = float(np.percentile(abs(dx[mask]), 95))
        info["abs_dy_p95"] = float(np.percentile(abs(dy[mask]), 95))
    if vertical.any():
        info["reliable_abs_dy_p95"] = float(np.percentile(abs(dy[vertical]), 95))
    return info


def exposed(pair, wider, radius, roi=None, center=None, wide_ratio=2.0):
    """Find distinct textures continuing into the wider view on the same side.

    An exposed patch must be absent from the opposing view, and from the
    center view when supplied. A visible background neighbor must move by
    the same amount in the wider capture. These are candidate regions for
    inspection, never a substitute for a camera and history trace.
    """
    found = []
    scale = wide_ratio - 1
    if not np.isfinite(scale) or scale <= 0:
        raise ValueError("wide ratio must be greater than one")
    for side, image in enumerate(pair):
        points = grid(image.shape, radius, roi, dense=True)
        pts = textured(image, points, 7)
        delta, dy, residual, wide, _ = match(image, wider[side], pts, radius)
        opposite, _, mismatch, common, _ = match(image, pair[1 - side], pts, radius)
        visible = wide.astype(bool) & (abs(delta) >= 1) & (dy == 0)
        candidate = visible & (mismatch > 0.95) & (residual < 0.46)
        # A patch straddling a stretched column can be distinctive even
        # though the entire uncovered area just repeats that one column.
        gradients = abs(np.diff(patches(image, pts), axis=2)).mean(axis=1)
        candidate &= gradients.min(axis=1) > 1
        # If a world point projects to x at center and x + d in this eye,
        # it moves -2d to the opposite eye and (wide_ratio - 1)d to the wider eye.
        anchor = wide.astype(bool) & common.astype(bool) & (dy == 0)
        anchor &= abs(delta / scale + opposite / 2) <= 1
        if center is not None:
            middle, _, missing, same, _ = match(image, center, pts, radius)
            candidate &= missing > 1.05
            anchor &= same.astype(bool) & (abs(delta / scale + middle) <= 1)
        # Require two visible surfaces, ordered along the scanline. The left
        # eye uncovers the background on the left of the nearer silhouette.
        direction = 1 if side == 0 else -1
        evidence = []
        for i in np.flatnonzero(candidate):
            x, y = pts[i]
            row = slice(*np.searchsorted(pts[:, 1], [y, y + 1]))
            dx = direction * (pts[row, 0] - x)
            parallax = direction * (delta[row] - delta[i]) / scale
            background = anchor[row] & (dx <= -4) & (dx >= -radius) & (abs(parallax) <= 1)
            foreground = anchor[row] & (dx >= 4) & (dx <= parallax + 8) & (parallax >= 3)
            if background.any() and foreground.any():
                evidence.append([int(x), int(y), int(delta[i])])
        found.append({"tested": len(pts), "confirmed_in_wider": int(visible.sum()),
                      "anchors": int(anchor.sum()), "candidates": len(evidence),
                      "rows": len({p[1] for p in evidence}),
                      "examples_x_y_dx": evidence[:8]})
    return {"center_exclusion": center is not None, "left": found[0], "right": found[1]}


def motion(pairs, roi=None):
    """Use motion at zero separation to expose staggered time samples."""
    l, r = pairs[0]
    x, y, w, h = roi or (0, 0, l.shape[1], l.shape[0])
    def crop(image):
        return image[y:y + h, x:x + w]

    def mae(a, b):
        return float(np.mean(abs(crop(a) - crop(b))))

    changes, skew, duplicate = [], [], 0
    for a, b in pairs[1:]:
        step = (mae(a, l) + mae(b, r)) / 2
        if step < 0.5:
            duplicate += 1
        else:
            changes.append(step)
            skew.append((mae(a, b) + mae(l, r)) / (2 * step))
        l, r = a, b
    stats = {"moving_transitions": len(changes), "near_duplicates": duplicate}
    if changes:
        stats["same_eye_step_mae"] = round(float(np.median(changes)), 3)
        stats["intra_over_step_p90"] = round(float(np.percentile(skew, 90)), 3)
    return stats


def analyze(pairs, zero=False, radius=None, roi=None, wide=None, center=None, wide_ratio=2.0):
    h, w = pairs[0][0].shape
    radius = radius or max(8, round(w * 0.055))
    if radius < 4 or 2 * radius + 10 >= w:
        raise ValueError("invalid disparity search radius")
    if any(eye.shape != (h, w) for pair in pairs + ([wide] if wide else []) for eye in pair):
        raise ValueError("eye size changed between frames")
    errors = []
    info = {"packed_eye": [w, h], "frames": len(pairs), "zero_baseline": zero}
    stats = [disparity(pair, radius, roi) for pair in pairs]
    info["disparity"] = stats
    for i, row in enumerate(stats):
        if row["matches"] < max(20, 0.12 * row["textured"]):
            errors.append(f"frame {i}: insufficient reliable texture")
            continue
        lo, _, hi = row["dx_p05_50_95"]
        if row["vertical_matches"] < max(20, row["matches"] / 3):
            errors.append(f"frame {i}: insufficient vertical texture")
        elif row["reliable_abs_dy_p95"] > 1:
            errors.append(f"frame {i}: vertical mismatch")
        if zero and row["abs_dx_p95"] > 1:
            errors.append(f"frame {i}: nonzero disparity at zero baseline")
        if not zero and hi - lo < max(2, 0.002 * w):
            errors.append(f"frame {i}: flat or uniform horizontal displacement")
    if len(pairs) > 1:
        info["motion"] = motion(pairs, roi)
        if info["motion"]["moving_transitions"] < 3:
            errors.append("need at least three moving transitions")
        elif zero and info["motion"]["intra_over_step_p90"] > 0.5:
            errors.append("eye mismatch during zero-baseline motion")
    if wide:
        info["exposed"] = exposed(pairs[0], wide, radius, roi, center, wide_ratio)
        if not any(info["exposed"][key]["rows"] >= 3 for key in ("left", "right")):
            errors.append("no region with enough new texture to inspect")
    info["errors"] = errors
    info["ok"] = not errors
    return info


def main():
    app = argparse.ArgumentParser(description=__doc__)
    app.add_argument("image", nargs="+", help="One packed frame or a time-ordered motion burst")
    app.add_argument("--wide", help="Same locked scene captured with a wider baseline")
    app.add_argument("--wide-ratio", type=float, default=2.0, help="Wider separation / first separation (default 2)")
    app.add_argument("--center", help="Same locked scene in mono, used with --wide")
    app.add_argument("--zero", action="store_true", help="Paired zero separation control")
    app.add_argument("--radius", type=int, help="Horizontal search limit in packed pixels")
    app.add_argument("--roi", type=int, nargs=4, metavar=("X", "Y", "W", "H"))
    args = app.parse_args()
    if args.center and not args.wide or args.wide and (args.zero or len(args.image) != 1):
        app.error("--wide needs a single stereo capture; --center needs --wide")
    pairs = [load(path) for path in args.image]
    center = None
    if args.center:
        h, w = pairs[0][0].shape
        with Image.open(args.center) as shot:
            if shot.size not in ((w, h), (2 * w, h)):
                app.error("mono capture should match a single eye or the combined output")
            center = np.asarray(shot.convert("L").resize((w, h), Image.Resampling.BOX), dtype=np.float32)
    info = analyze(pairs, args.zero, args.radius, args.roi, load(args.wide) if args.wide else None,
                   center, args.wide_ratio)
    print(json.dumps(info, indent=2))
    return 0 if info["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
