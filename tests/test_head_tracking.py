#!/usr/bin/env python3
"""Synthetic tracking regressions without a display, game or sensor."""

import math
import re
import unittest

import numpy as np

import head_trace
import head_views
import pair_trace
from test_pairs import trace


STAGES = [dict(pair=1, x=0, y=0, z=600),
          dict(pair=16, x=40, y=0, z=600, ramp=.5),
          dict(pair=31, x=-40, y=20, z=550),
          dict(pair=46, x=0, y=0, z=600, tracked=False),
          dict(pair=61, stale=True),
          dict(pair=111, x=0, y=0, z=600)]


def pose(pair):
    if pair < 16 or pair >= 95:
        return 0., 0., 1.
    if pair < 31:
        return 80 / 597 * min(1, (pair - 16) / 5), 0., 1.
    weight = min(1., (95 - pair) / 4)
    return -weight * 80 / 597, weight * 40 / 597 * 16 / 9, 1 - weight / 12


def series():
    for line in trace(count=130):
        if not line.startswith(("pair-camera", "SL eye")):
            yield line
            continue
        pair, eye = map(int, re.search(r"pair=(\d+) eye=(\d+)", line).groups())
        x, y, k = pose(pair)
        shift = .006 if eye else -.006
        mx, my, mz = -3 * x, 3 * y * 9 / 16, 3 * (1 - k)
        origin = f"{mx - 3 * shift},{my},{mz}"
        common = f"headX={x} headY={y} headScale={k} p00={-k} p11={16 / 9 * k}"
        if line.startswith("SL eye"):
            yield (line.split(" position=")[0] + f" position={origin} proj={x + shift},{y} "
                   f"jitter=.25,-.375 {common} previousHeadScale={pose(pair - 1)[2]} fov={2 * math.atan(1/k)}")
        else:
            yield (f"[{pair * 100} 22] " + line.split(" origin=")[0] +
                   f" origin={origin} offset={-3 * shift} shift={shift} prior=" + line.split(" prior=")[1] +
                   f" p20={x + shift + .5 / 2560} p21={y + .75 / 1440} {common} headCenter={mx},{my},{mz}"
                   " axisX=1,0,0 up=0,1,0 axis=0,0,1 convergence=3 separation=.006")


class Tracking(unittest.TestCase):
    def test_window_pixels(self):
        # Left-minus-right disparities -3 and +4 over two frontoparallel
        # surfaces. Pixel motion reverses at the convergence plane.
        source = np.random.default_rng(20).uniform(0, 255, (180, 320)).astype(np.float32)

        def render(x=0, y=0, flat=False):
            def eye(left):
                strips = [np.roll(texture, (d * y, d * left - x * (1 if flat else d)), (0, 1))
                          for d, texture in zip((-3, 4), np.vsplit(source, 2))]
                return np.repeat(np.vstack(strips), 2, axis=0)
            return eye(1), eye(0)

        base = render()
        def verify(moved, x=4, y=0):
            return head_views.check(base, moved, x * 3, y * 3, width=500)["ok"]

        self.assertTrue(verify(render(4)))
        self.assertTrue(verify(render(0, -3), 0, -3))
        self.assertTrue(verify(base, 0))
        self.assertFalse(verify(render(-4)))
        self.assertFalse(verify(render(4, flat=True)))
        self.assertFalse(verify((render(4)[0], base[1])))
        self.assertFalse(verify(render(4), 0))

    def test_projection(self):
        report = head_trace.check(series(), STAGES, (2560, 1440), check_fov=True)
        self.assertTrue(report["ok"], report)
        self.assertEqual(report["trace"]["counts"]["window_pairs"], 128)
        self.assertEqual(len(report["phases"]), 7)
        with self.assertRaisesRegex(ValueError, "field of view"):
            stale = (re.sub(r"fov=.*", "fov=1.5708", line) for line in series())
            head_trace.check(stale, STAGES, (2560, 1440), check_fov=True)

    def test_corrupt_trace(self):
        for old, new in (("jitter=.25,-.375", "jitter=.25,.375"),
                         ("headCenter=0.402", "headCenter=0.502"),
                         ("previousHeadScale=0.91", "previousHeadScale=0.99"),
                         ("proj=0.128", "proj=0.120"),
                         ("sign=-1", "sign=1"),
                         ("up=0,1,0", "up=0,-1,0"),
                         ("headX=-0.134", "headX=-0.135")):
            with self.subTest(old=old):
                report = pair_trace.check((line.replace(old, new) for line in series()), gpu=True,
                                          render_size=(2560, 1440))
                self.assertFalse(report["ok"], report)

    def test_wrong_page(self):
        for i, change in ((0, dict(x=40)), (1, dict(x=-40)), (1, dict(ramp=1)), (2, dict(z=650)),
                          (3, dict(tracked=True)), (4, dict(pair=49)), (4, dict(pair=80))):
            with self.subTest(stage=i, change=change), self.assertRaises(ValueError):
                plan = [dict(s) for s in STAGES]
                plan[i].update(change)
                head_trace.check(series(), plan, (2560, 1440))


if __name__ == "__main__":
    unittest.main()
