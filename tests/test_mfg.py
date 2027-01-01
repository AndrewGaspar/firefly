#!/usr/bin/env python3
"""Deterministic controls for the final stereo output checks."""
import struct
import unittest

import numpy as np

import mfg_output
import mfg_trace
from test_pairs import trace as camera_trace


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

    def test_join(self):
        config = ["settings loaded: enabled=1 method=cameras dlaa=1 mfg=4 scale=0",
                  "DLSS evaluated depth=3840x2160 mode=6 scale=0"]
        events = [*camera_trace(), *trace()]
        marks = [(5, 0), (6, 1), (6, 2), (6, 3), (6, 0)]
        meta = [{"width": 3840, "height": 2160, "present": i, "time_mono_ns": (240+i*10)*10**6}
                for i in range(5)]
        stats = mfg_output.link_trace(config + events, marks, meta, 4)
        self.assertEqual((stats["first"], stats["last"]), (5, 6))
        with self.assertRaises(ValueError):
            mfg_output.link_trace(config[:1] + events, marks, meta, 4)
        with self.assertRaises(ValueError):
            mfg_output.link_trace(config + events, [(9, 0)] + marks[1:], meta, 4)
        quality = ["settings loaded: enabled=1 method=cameras dlaa=0 mfg=4 scale=3 model=11",
                   "DLSS evaluated depth=2560x1440 mode=3 scale=0"]
        mfg_output.link_trace(quality + events, marks, meta, 4, quality=True)
        with self.assertRaises(ValueError):
            mfg_output.link_trace(quality + events, marks, meta, 4)
        with self.assertRaises(ValueError):
            mfg_output.link_trace(quality + events, marks, meta, 4, quality=True, neural=True)
        for wrong in (config, [quality[0].replace("model=11", "model=13"), quality[1]],
                      [quality[0], quality[1].replace("scale=0", "scale=67")]):
            with self.assertRaises(ValueError):
                mfg_output.link_trace(wrong + events, marks, meta, 4, quality=True)

    def test_ring(self):
        data = bytearray(4096 + 128 * 16)
        struct.pack_into("<8s4HIIQ", data, 0, b"QUQVRING", 1, 4096, 128, 2, 16, 1, 10**9)
        struct.pack_into("<Q", data, 64, 18)
        # Slot 15 committed, slot 0 wrapped to the next generation, slot 1 still busy.
        for slot, seq in [(15, 16), (0, 17), (1, 18)]:
            commit = seq if slot != 1 else seq | 1 << 63
            struct.pack_into("<QHBBIQq8q", data, 4096 + slot * 128, commit, 1, 32, 8, 42, seq,
                             seq*100, seq*100, seq*100+5, 0, 1, 0, seq, seq, 1)
        self.assertEqual(mfg_output.read_ring(data, 42), [(16, 1600, 0, 32), (17, 1700, 0, 32)])
        self.assertEqual(mfg_output.read_ring(data, 41), [])
        with self.assertRaises(ValueError):
            mfg_output.read_ring(data[:-1], 42)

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

    def test_neural_trace(self):
        def enhanced(mult):
            for line in trace():
                if "eye=0 index=1 " in line:
                    pair = int(line.split("pair=")[1].split()[0])
                    for eye in (0, 1):
                        yield (f"DLSS-NR evaluation result=0x1 pair={pair} eye={eye} "
                               f"handle={32 + eye:x} reset=0")
                if mult > 1:
                    yield line
                if "MFG real" in line:
                    yield line.replace("MFG real", "NR real")

        for mult in (1, 4):
            lines = list(enhanced(mult))
            events = mfg_trace.parse(lines, neural=True)
            result = mfg_trace.check(events, 5, 9, mult, neural=True)
            self.assertEqual(result["neural_evaluations"], 10)
            self.assertEqual(result["generated"], 5 * (mult - 1))
            for bad in (lines[1:], lines[:-1], lines[:2] + lines,
                        [line.replace("handle=21", "handle=20") for line in lines]):
                with self.assertRaises(ValueError):
                    mfg_trace.check(mfg_trace.parse(bad, neural=True), 5, 9, mult, neural=True)
        lines = ["settings loaded: enabled=1 method=cameras dlaa=0 mfg=4 scale=3 model=11",
                 "DLSS evaluated depth=2560x1440 mode=3 scale=0", *camera_trace(), *enhanced(4)]
        joined = mfg_output.verify_trace(lines, mfg_trace.parse(lines), 5, 6, 4, [3840, 2160],
                                         quality=True, neural=True)
        self.assertEqual(joined["present"]["neural_evaluations"], 4)
        for old, new in [("NR real pair=5 result=0 qpc=240", "NR real pair=5 result=0 qpc=241"),
                         ("handle=20", "handle=10")]:
            bad = [line.replace(old, new) for line in enhanced(4)]
            with self.assertRaises(ValueError):
                mfg_trace.check(mfg_trace.parse(bad, neural=True), 5, 9, 4, neural=True)

    def test_trace_timing(self):
        def timed():
            for line in trace():
                if "qpc=" in line:
                    qpc = int(line.split("qpc=")[1].split()[0])
                    line += f" start={qpc - 1}"
                yield line

        events = mfg_trace.parse(timed())
        report = mfg_trace.check(events, 5, 9, 4)
        self.assertEqual(report["slot_median_ms"], [10] * 4)
        self.assertEqual(report["blocked_p50_p95_ms"], [1, 1])
        clocks = [f"pair-clock pair={pair} eye={eye} time={pair} dt={step} "
                  f"other={pair} otherdt={step} valid=1"
                  for pair in range(5, 10) for eye, step in enumerate((0.04, 0))]
        result = mfg_trace.simulation(clocks, events, 5, 9)
        self.assertEqual(result["game_ms"], result["wall_ms"])
        with self.assertRaises(ValueError):
            mfg_trace.simulation(clocks[:-1], events, 5, 9)
        clocks[-1] = clocks[-1].replace("dt=0", "dt=0.01")
        with self.assertRaises(ValueError):
            mfg_trace.simulation(clocks, events, 5, 9)

    def test_trace(self):
        result = mfg_trace.check(mfg_trace.parse(trace()), 5, 9, 4)
        self.assertEqual((result["base"]["fps"], result["output"]["fps"]), (25, 100))
        for old, new in [("handle=11", "handle=10"), ("qpc=210", "qpc=220"), ("reset=0", "reset=1")]:
            with self.assertRaises(ValueError):
                mfg_trace.check(mfg_trace.parse(line.replace(old, new) for line in trace()), 5, 9, 4)


if __name__ == "__main__":
    unittest.main()
