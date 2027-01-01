#!/usr/bin/env python3
"""Compare one disoccluded patch against its continuation at twice the baseline."""

import argparse
import json

import numpy as np
from PIL import Image

from pair_views import load


def compare(pair, wide, center, eye, box, shift, legacy=None, legacy_wide=None):
    """Use the same wall-space point in all views, assuming a static camera."""
    x, y, w, h = box
    shape = pair[eye].shape

    def region(image, offset):
        left = x + offset
        if image.shape != shape:
            raise ValueError("all packed eyes must have the same dimensions")
        if w < 2 or h < 1 or left < 0 or y < 0 or left + w > shape[1] or y + h > shape[0]:
            raise ValueError("patch outside view or too small")
        return image[y:y + h, left:left + w]

    reference = region(wide[eye], shift)
    result = {}

    def sample(name, image, offset):
        patch = region(image, offset)
        result[name] = {
            "x": x + offset,
            "mae_to_wide": round(float(abs(patch - reference).mean()), 3),
            "mean_abs_horizontal_difference": round(float(abs(np.diff(patch, axis=1)).mean()), 3),
        }

    sample("center", center, -shift)
    sample("opposite", pair[1 - eye], -2 * shift)
    sample("camera", pair[eye], 0)
    sample("camera_wide", wide[eye], shift)
    if legacy is not None:
        sample("depth", legacy[eye], 0)
    if legacy_wide is not None:
        sample("depth_wide", legacy_wide[eye], shift)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("camera")
    parser.add_argument("wide", help="Same view at twice the separation")
    parser.add_argument("center", help="Full-width mono screenshot")
    parser.add_argument("--eye", required=True, choices=("left", "right"))
    parser.add_argument("--box", required=True, type=int, nargs=4, metavar=("X", "Y", "W", "H"))
    parser.add_argument("--shift", required=True, type=int, help="Signed X shift into the wider view")
    parser.add_argument("--depth", help="Legacy capture at the original separation")
    parser.add_argument("--depth-wide", help="Legacy capture at twice the separation")
    args = parser.parse_args()
    pair = load(args.camera)
    h, w = pair[0].shape
    with Image.open(args.center) as shot:
        if shot.size != (2 * w, h):
            parser.error("mono screenshot must match the packed output size")
        center = np.asarray(shot.convert("L").resize((w, h), Image.Resampling.BOX), dtype=np.float32)
    result = compare(pair, load(args.wide), center, int(args.eye == "right"), args.box, args.shift,
                     load(args.depth) if args.depth else None, load(args.depth_wide) if args.depth_wide else None)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
