"""Image-only checks with synthetic left and right views."""

import json
from pathlib import Path
import tempfile
import unittest

import numpy as np

import eye_outliers as review


class Outliers(unittest.TestCase):
    def test_matching_disparity_at_search_limits(self):
        for dx in (-review.FAR, review.NEAR):
            a = np.zeros((40, 100), np.float32)
            b = a.copy()
            a[15, 50] = b[15 + review.VERTICAL, 50 - dx] = 255
            self.assertFalse(review.excess(a, b, review.NEAR, review.FAR).any())
            self.assertFalse(review.excess(b, a, review.FAR, review.NEAR).any())

    def test_no_edge_wrap(self):
        a = np.zeros((40, 100), np.float32)
        b = a.copy()
        # Incomplete search windows on all four edges are excluded.
        a[0, 50] = a[-1, 50] = a[20, 0] = a[20, -1] = 255
        self.assertFalse(review.excess(a, b, review.NEAR, review.FAR).any())
        # A bright opposite corner cannot match the first valid pixel.
        a[review.VERTICAL, review.NEAR] = b[-1, -1] = 255
        self.assertEqual(review.excess(a, b, review.NEAR, review.FAR).sum(), 255)

    def test_dark_patch_and_box(self):
        a = np.full(review.SIZE[::-1], 100, np.float32)
        b = a.copy()
        b[100:120, 200:220] = 0
        score, counts, point = review.inspect((a, b), (200, 100, 20, 20))
        self.assertEqual(point, ("R", 210, 110))
        self.assertEqual(score, 85)
        self.assertEqual(tuple(counts), (0, 400))
        self.assertIsNone(review.inspect((a, b), (0, 0, 100, 100))[2])
        with self.assertRaises(ValueError):
            review.inspect((a, b), (-1, 0, 20, 20))

    def test_ranking_without_timing_or_markers(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root)
            (path / "burst-7.json").write_text('{"frames": 3}')
            w, h = 480, 270
            meta = dict(width=w * 2, height=h, row_bytes=w * 8, bytes_per_pixel=4,
                        format=44, color_space=0)
            for i, value in enumerate((10, 255, 60)):
                pixels = np.zeros((h, w * 2, 4), np.uint8)
                pixels[100:110, 150:160, :3] = value
                pixels.tofile(path / f"burst-7-{i}.raw")
                (path / f"burst-7-{i}.json").write_text(json.dumps(meta))
            rows = review.rank(path, swap=True)
            self.assertEqual([row[0] for row in rows], [1, 2, 0])
            self.assertEqual(rows[0][3], ("R", 310, 210))
            self.assertIsNone(rows[-1][3])


if __name__ == "__main__":
    unittest.main()
