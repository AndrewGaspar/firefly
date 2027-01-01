#!/usr/bin/env python3
"""Estimate disparity of a half-SBS Quiver lab screenshot. Requires Pillow and NumPy."""

import argparse
import json

import numpy as np
from PIL import Image


def repeated_edges(path):
    """Measure long runs of near-identical columns at the four eye edges."""
    rgb = np.asarray(Image.open(path).convert("RGB"))
    left, right = np.hsplit(rgb, 2)
    width = left.shape[1]
    test = max(2, round(0.005 * width))
    band = max(test, round(0.04 * width))

    def repeat(eye):
        # Ignore letterboxing and featureless sky. Allow a one-code-value
        # rounding difference in each channel across a repeated strip.
        textured = np.ptp(eye[:, :band], axis=1).max(axis=1) > 10
        repeated = np.ptp(eye[:, :test], axis=1).max(axis=1) <= 1
        return {"textured_rows": int(textured.sum()),
                "repeated_rows": int((repeated & textured).sum())}

    return {"strip_px": test, "left_outer": repeat(left), "left_inner": repeat(left[:, ::-1]),
            "right_inner": repeat(right), "right_outer": repeat(right[:, ::-1])}


def interior_gaps(path):
    """Count long identical runs near interior colour changes in a lossless capture."""
    rgb = np.asarray(Image.open(path).convert("RGB"))
    left, right = np.hsplit(rgb, 2)
    width = left.shape[1]
    strip = max(4, round(width / 192))
    distance = max(1, round(width / 160))
    margin = max(distance, round(width / 40))

    def runs(eye):
        equal = np.all(eye[:, 1:] == eye[:, :-1], axis=2)
        transitions = np.diff(np.pad(equal.astype(np.int8), ((0, 0), (1, 1))), axis=1)
        rows, lo = np.nonzero(transitions == 1)
        _, hi = np.nonzero(transitions == -1)
        keep = (hi - lo + 1 >= strip) & (lo > margin) & (hi + margin < width - 1)
        rows, lo, hi = rows[keep], lo[keep], hi[keep]
        # A uniform background can repeat naturally. Look for a significant
        # colour change between patches on opposite sides of the run.
        a = eye[rows, lo - distance].astype(np.int16)
        b = eye[rows, hi + distance]
        contrast = np.abs(a - b).max(axis=1) > 20
        return {"rows": int(np.unique(rows[contrast]).size),
                "runs": int(contrast.sum()),
                "longest_px": int((hi - lo + 1)[contrast].max(initial=0))}

    return {"strip_px": strip, "left": runs(left), "right": runs(right)}


def hud_offset(image, crop):
    """Compare bright lettering on a dark background, using packed eye coordinates."""
    x, y, width, height = crop
    counts, centers = [], []
    clipped = False
    for eye in np.hsplit(image, 2):
        mask = eye[y:y + height, x:x + width] > 160
        rows, cols = np.nonzero(mask)
        counts.append(int(rows.size))
        if rows.size:
            centers.append(np.array([cols.mean(), rows.mean()]))
            clipped |= bool(mask[[0, -1], :].any() or mask[:, [0, -1]].any())
    result = {"bright_pixels": counts, "touches_boundary": clipped}
    if len(centers) == 2 and not clipped:
        result["centroid_dx_dy_px"] = (centers[0] - centers[1]).round(3).tolist()
    return result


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
            # Check vertical alignment independently at the best X. Ignore
            # the margins where a full +/-4 px search would wrap or clip.
            if y < 4 or y + block + 4 > h:
                continue
            col = x + i - radius
            rows = left[y - 4:y + block + 4, col:col + block]
            tiles = np.lib.stride_tricks.sliding_window_view(rows, (block, block))[:, 0]
            v = np.mean((tiles - patch) ** 2, axis=(1, 2))
            yield i - radius + subpixel, int(v.argmin()) - 4


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--radius", type=int, help="Maximum shift to search in packed pixels")
    parser.add_argument("--swapped", help="Another capture of this scene with swap_eyes toggled")
    parser.add_argument("--mono", help="Another capture of this scene with stereo off")
    parser.add_argument("--edges", action="store_true", help="Check for stretched eye boundaries")
    parser.add_argument("--gaps", action="store_true", help="Check for repeated interior pixels in PNGs")
    parser.add_argument("--hud-crop", nargs=4, type=int, metavar=("X", "Y", "W", "H"),
                        help="Compare bright HUD text in the same rectangle within each eye")
    args = parser.parse_args()

    def frame(path):
        return np.asarray(Image.open(path).convert("L"), dtype=np.float32)

    first = frame(args.image)
    h, total = first.shape
    if total % 2:
        parser.error("Expected an even width")
    w = total // 2
    radius = args.radius if args.radius is not None else max(4, round(w * 0.05))
    if radius < 2 or radius * 2 >= w:
        parser.error("Invalid search radius")
    if args.hud_crop:
        x, y, width, height = args.hud_crop
        if min(x, y) < 0 or min(width, height) < 1 or x + width > w or y + height > h:
            parser.error("HUD crop must fit in one eye")

    def summary(image):
        if image.shape != first.shape:
            parser.error("Use captures with the same dimensions")
        left, right = np.hsplit(image, 2)
        matches = list(measure(left, right, radius))
        result = {"matches": len(matches)}
        if matches:
            dx, dy = np.transpose(matches)
            p = np.percentile(dx, [5, 50, 95])
            result["p05_p50_p95_px"] = p.round(3).tolist()
            result["p05_p50_p95_percent"] = (100 * p / w).round(3).tolist()
            result["vertical_p95_abs_px"] = round(float(np.percentile(abs(dy), 95)), 3)
        return result

    report = {"eye_width": w, "height": h, **summary(first)}
    if args.edges:
        report["edges"] = repeated_edges(args.image)
    if args.gaps:
        report["gaps"] = interior_gaps(args.image)
    if args.hud_crop:
        report["hud"] = hud_offset(first, args.hud_crop)
    if args.swapped:
        swapped = summary(frame(args.swapped))
        report["swapped"] = swapped
        if report["matches"] and swapped["matches"]:
            # The 95th percentile becomes the negative 5th percentile.
            p = np.array(report["p05_p50_p95_px"])
            residual = p + swapped["p05_p50_p95_px"][::-1]
            report["swap_residual_px"] = residual.round(3).tolist()
    if args.mono:
        # A mono image should have far fewer matches across its two halves.
        # This count is descriptive. Uniform surfaces can match by chance.
        report["mono"] = summary(frame(args.mono))
    print(json.dumps(report))


if __name__ == "__main__":
    main()
