#!/usr/bin/env python3
"""Synthetic camera-pair controls. No game, GPU, or private capture needed."""

import unittest

import numpy as np

import coplanar
import occlusion_patch
import pair_trace
import pair_transition
import pair_views


def trace(zero=False, count=12):
    for pair in range(1, count + 1):
        reset = int(pair == 1)
        for eye in (0, 1):
            n = pair * 2 + eye
            tag = f"frame={n} pair={pair} eye={eye}"
            step = 0 if zero else 1 - 2 * eye
            history = 0 if reset else n - 2
            dt = 0 if eye else 0.02
            yield (f"pair-clock {tag} time={pair} dt={dt} other={pair} otherdt={dt} "
                   f"sim={pair + eye} valid=1")
            yield (f"pair-camera {tag} reset={reset} center=0,0,0 origin={step},0,0 offset={step} "
                   f"p00=-1 p20={-step} p21=0 shift={-step} prior={history}")
            yield f"pair-render {tag} reset={reset}"
            yield f"SL eye {tag} position={step},0,0 proj={-step},0 jitter=0.1,-0.2 reset={reset}"
            yield f"DLSS history {tag} reset={reset} handle={16 + eye:x} twin=1 result=0x1"
            yield (f"GPU eye serial={n} frame={n} expected={eye} seen=1 "
                   f"evaluated={n} eye={eye} sign={-step} matched=1")
            action = "pair" if eye else ("flat" if reset else "repeat")
            l = n - 2 + eye
            r = l + 1 if l else 0
            yield (f"stereo: camera serial={n} {tag} reset={reset} action={action} "
                   f"left={l} right={r} swap=0 held=0 requested=0")


class Trace(unittest.TestCase):
    def test_input_size_transition(self):
        # Pair 4 has different input dimensions between eyes. All repeats
        # must still show frames 6 and 7 from the previous completed pair.
        for held in (0, 1):
            lines = ["stereo: camera frame=0 pair=0 action=flat"] * 2
            lines.append("pair-size-change frame=9 pair=4")
            for line in trace():
                if "stereo: camera serial=9 " in line:
                    line = line.replace("action=pair", "action=repeat")
                line = line.replace("left=8 right=9", "left=6 right=7")
                if "action=repeat" in line:
                    line = line.replace("held=0", f"held={held}")
                lines.append(line)
            self.assertEqual(pair_transition.check(lines, held), [4])
            self.assertFalse(pair_trace.check(lines)["ok"])
            with self.assertRaises(ValueError):
                pair_transition.check(lines + ["MFG generated pair=4 index=1"], held)
            with self.assertRaises(ValueError):
                pair_transition.check(lines, not held)
            with self.assertRaises(ValueError):
                pair_transition.check((s.replace("left=6", "left=8") for s in lines), held)

    def test_complete(self):
        for zero in (False, True):
            report = pair_trace.check(trace(zero), zero=zero, gpu=True)
            self.assertTrue(report["ok"], report)
        self.assertFalse(pair_trace.check(trace(True))["ok"])
        self.assertFalse(pair_trace.check([])["ok"])

    def test_violations(self):
        for old, new in (("time=4 dt=0 ", "time=5 dt=0 "),
                         ("sim=5 valid", "sim=6 valid"),
                         ("prior=8", "prior=9"),
                         ("handle=11", "handle=10"),
                         ("twin=1", "twin=0"),
                         ("result=0x1", "result=0"),
                         ("origin=1", "origin=0"),
                         ("position=1", "position=-1"),
                         ("proj=-1", "proj=1"),
                         ("sign=-1", "sign=1"),
                         ("evaluated=5", "evaluated=6"),
                         ("GPU eye serial=6", "unused serial=6"),
                         ("p20=-1", "p20=0"),
                         ("action=repeat left=6", "action=repeat left=4"),
                         ("serial=5 ", "serial=6 "),
                         ("pair-render frame=5", "unused frame=5")):
            with self.subTest(old=old):
                report = pair_trace.check((line.replace(old, new) for line in trace()), gpu=True)
                self.assertFalse(report["ok"], report)


class Views(unittest.TestCase):
    def setUp(self):
        rng = np.random.default_rng(11)
        # Two textured planes with a sharp foreground silhouette.
        self.back, self.front = rng.uniform(0, 255, (2, 140, 320)).astype(np.float32)

    def view(self, side):
        background = np.roll(self.back, -4 * side, axis=1)
        start = 90 + 10 * side
        background[:, start:start + 120] = self.front[:, :120]
        return background

    def test_coplanar(self):
        # Three features on a slanted plane. Move only the middle one.
        subject = (144, 50, 32, 36)
        refs = [(64, 50, 32, 36), (224, 50, 32, 36)]
        for shift in (0, 11):
            right = self.front.copy()
            for x, dx in ((64, 4), (144, 6 + shift), (224, 8)):
                right[:, x-dx-4:x-dx+36] = self.back[:, x-4:x+36]
            result = coplanar.check((self.back, right), subject, refs, 24)
            self.assertEqual(result, (6 + shift, 4, 8, 6))
        with self.assertRaisesRegex(ValueError, "insufficient"):
            coplanar.check((self.back, self.front), subject, refs, 24)
        with self.assertRaisesRegex(ValueError, "bracket"):
            coplanar.check((self.back, right), subject, refs[:1] * 2, 24)

    def test_occlusion(self):
        eyes = (self.view(1), self.view(-1))
        wide = (self.view(2), self.view(-2))
        report = pair_views.analyze([eyes], radius=32, wide=wide, center=self.view(0))
        self.assertTrue(report["ok"], report)
        for side in ("left", "right"):
            self.assertGreater(report["exposed"][side]["rows"], 10)
        self.assertFalse(pair_views.analyze([eyes], radius=32, wide=eyes)["ok"])

    def test_occlusion_repeated_edge(self):
        # Fill each hidden half with the last visible column of the center
        # image. The foreground still moves in front of this false background.
        self.back[:, 90:150] = self.back[:, 89:90]
        self.back[:, 150:210] = self.back[:, 210:211]
        eyes = (self.view(1), self.view(-1))
        wide = (self.view(2), self.view(-2))
        report = pair_views.analyze([eyes], radius=32, wide=wide, center=self.view(0))
        self.assertFalse(report["ok"], report)
        self.assertEqual(report["exposed"]["left"]["candidates"], 0)
        self.assertEqual(report["exposed"]["right"]["candidates"], 0)

    def test_background_patch(self):
        eyes = (self.view(1), self.view(-1))
        wide = (self.view(2), self.view(-2))
        center = self.view(0)
        self.back[:, 90:210] = self.back[:, 89:90]
        legacy = (self.view(1), self.view(-1))
        report = occlusion_patch.compare(eyes, wide, center, 0, (90, 20, 7, 60), -4, legacy)
        self.assertEqual(report["camera"]["mae_to_wide"], 0)
        for name in ("center", "opposite", "depth"):
            self.assertGreater(report[name]["mae_to_wide"], 20)
        self.assertEqual(report["depth"]["mean_abs_horizontal_difference"], 0)

    def test_duplicate_and_flat_shift(self):
        for dx in (0, 5):
            pair = (self.back, np.roll(self.back, dx, axis=1))
            self.assertFalse(pair_views.analyze([pair])["ok"])

    def test_vertical_shift_and_ambiguity(self):
        # Smooth texture still matches horizontally after shifting by two rows.
        # Vertical stripes alone offer no evidence for vertical alignment.
        eyes = (self.view(1), self.view(-1))
        smoothed = eyes
        for _ in range(10):
            smoothed = [(np.roll(im, 1, axis=0) + im + np.roll(im, -1, axis=0)) / 3 for im in smoothed]
        self.assertTrue(pair_views.analyze([smoothed], radius=32)["ok"])
        for shift in (-2, 2):
            pair = (np.roll(smoothed[0], shift, axis=0), smoothed[1])
            errors = pair_views.analyze([pair], radius=32)["errors"]
            self.assertIn("frame 0: vertical mismatch", errors)
        stripes = [np.repeat(im[:1], im.shape[0], axis=0) for im in eyes]
        self.assertIn("frame 0: insufficient vertical texture",
                      pair_views.analyze([stripes], radius=32)["errors"])

    def test_zero_baseline_motion(self):
        frames = [np.roll(self.back, i * 4, axis=1) for i in range(6)]
        good = pair_views.analyze(list(zip(frames, frames)), zero=True)
        self.assertTrue(good["ok"], good)
        self.assertFalse(pair_views.analyze(list(zip(frames, frames[1:])), zero=True)["ok"])
        self.assertFalse(pair_views.analyze([(self.back, self.back)] * 5, zero=True)["ok"])


if __name__ == "__main__":
    unittest.main()
