#!/usr/bin/env python3
"""Check text against two flanking details on a flat surface in a rectified SBS image."""
import argparse

import numpy as np

from pair_views import disparity, load


def check(pair, subject, references, radius):
    """All regions are (x, y, width, height) within the packed left eye."""
    if not 1 < radius < pair[0].shape[1] / 2:
        raise ValueError("invalid search radius")
    if len(references) != 2:
        raise ValueError("supply exactly two reference patches")

    def sample(name, box):
        # Reverse the search to start at the left patch. Keep the usual
        # left-minus-right sign, positive in front of the display.
        result = disparity(pair[::-1], radius, box)
        if result["matches"] < max(20, 0.2 * result["textured"]):
            raise ValueError(f"{name}: insufficient reliable matches")
        low, median, high = result["dx_p05_50_95"]
        if high - low > 4:
            raise ValueError(f"{name}: inconsistent disparity, select a smaller or clearer feature")
        return -median

    actual = sample("subject", subject)
    first, second = (sample(f"reference {i}", box) for i, box in enumerate(references, 1))
    # Disparity on a plane varies linearly along an image line. Two
    # references cannot predict disparity outside that line.
    p, a, b = [np.array(box[:2]) + np.array(box[2:]) / 2 for box in (subject, *references)]
    axis = b - a
    if not 0 < (p - a) @ axis < axis @ axis:
        raise ValueError("reference centers must bracket the subject")
    fraction = ((p - a) @ axis) / (axis @ axis)
    if np.any(abs(a + fraction * axis - p) > np.array(subject[2:]) / 2):
        raise ValueError("align the two reference centers with the subject")
    expected = first + fraction * (second - first)
    return actual, first, second, expected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    box = dict(type=int, nargs=4, metavar=("X", "Y", "W", "H"), required=True)
    parser.add_argument("--subject", **box, help="Text patch in the packed left eye")
    parser.add_argument("--reference", action="append", **box,
                        help="Use twice, with one patch on each side of the text")
    parser.add_argument("--radius", type=int, help="Search radius in packed pixels (default 5%% of eye width)")
    parser.add_argument("--tolerance", type=float, default=2, help="Maximum absolute residual in pixels")
    args = parser.parse_args()
    if not 0 <= args.tolerance < np.inf:
        parser.error("expected a finite nonnegative tolerance")
    try:
        pair = load(args.image)
        radius = args.radius if args.radius is not None else round(pair[0].shape[1] * 0.05)
        actual, first, second, expected = check(pair, args.subject, args.reference, radius)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    residual = actual - expected
    print(f"Packed px (L-R)  subject {actual:.2f}  references {first:.2f}, {second:.2f}  "
          f"expected {expected:.2f}  residual {residual:+.2f}")
    raise SystemExit(int(abs(residual) > args.tolerance))


if __name__ == "__main__":
    main()
