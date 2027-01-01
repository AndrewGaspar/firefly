#!/usr/bin/env python3
"""Deterministic controls for the final stereo output checks."""
import unittest

import numpy as np

import mfg_output
import mfg_trace


def pan():
    world = np.random.default_rng(212).uniform(15, 240, size=(144, 280)).astype(np.float32)
    pairs = []
    for i in range(5):
        left = np.roll(world, i * 4, axis=1)
        right = np.roll(left, -7, axis=1)
        right[:72] = np.roll(left[:72], 4, axis=1)
        pairs.append((left, right))
    return pairs


def trace():
    for pair in range(5, 10):
        for eye in range(2):
            for index in range(1, 4):
                yield (f"MFG evaluate pair={pair} eye={eye} index={index} count=3 "
                       f"handle={16+eye:x} reset=0 result=0x1")
        for index in range(1, 4):
            yield f"MFG generated pair={pair} index={index} count=3 result=0 qpc={pair*40+index*10}"
        yield f"MFG real pair={pair} result=0 qpc={pair*40+40} frequency=1000"


class Generation(unittest.TestCase):
    def check(self, images):
        return mfg_output.verify_images(images, [(255, 0), (0, 1), (0, 2), (0, 3), (0, 0)], 4, 22)["errors"]

    def test_stereo(self):
        self.assertEqual(self.check(pan()), [])

    def test_frozen_eye(self):
        p = pan()
        p[2] = (p[2][0], p[1][1])
        self.assertTrue(any("repeated" in error for error in self.check(p)))

    def test_duplicate_eyes(self):
        p = pan()
        p[2] = (p[2][0], p[2][0])
        self.assertTrue(any("flat" in error for error in self.check(p)))

    def test_reordered(self):
        p = pan()
        p[1], p[2] = p[2], p[1]
        self.assertTrue(any("phase" in error for error in self.check(p)))

    def test_blended(self):
        p = pan()
        p[2] = tuple((l + r) / 2 for l, r in zip(p[0], p[-1]))
        self.assertTrue(self.check(p))

    def test_tag(self):
        eyes = [np.array([[(t >> b & 1) * 255 for b in range(16)]]) for t in (0xaa44, 0xab44)]
        self.assertEqual(mfg_output.decode(eyes), (68, 5))
        with self.assertRaises(ValueError):
            mfg_output.decode(eyes[::-1])
        eyes[0][0, 0] ^= 255
        with self.assertRaises(ValueError):
            mfg_output.decode(eyes)

    def test_trace(self):
        result = mfg_trace.check(mfg_trace.parse(trace()), 5, 9, 4)
        self.assertEqual((result["base"]["fps"], result["output"]["fps"]), (25, 100))
        for old, new in [("handle=11", "handle=10"), ("qpc=210", "qpc=220"), ("reset=0", "reset=1")]:
            with self.assertRaises(ValueError):
                mfg_trace.check(mfg_trace.parse(line.replace(old, new) for line in trace()), 5, 9, 4)


if __name__ == "__main__":
    unittest.main()
