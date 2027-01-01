"""Synthetic camera traces for both scripted camera regressions."""

import unittest

from office_cut import check


def trace(phases=((5000, 10), (30, 50), (100, 250), (5000, 12)), cuts=False):
    """One complete pair every 100 ms, with optional cancelled left eyes."""
    pair = 0
    for stage, (far, count) in enumerate(phases):
        for i in range(-int(cuts and stage > 0), count):
            pair += 1
            for eye in ((0,) if i < 0 else (0, 1)):
                offset = -0.01 if eye else 0.01
                yield (f"[{100 * pair + eye} 7] pair-camera frame={2 * pair + eye} "
                       f"pair={pair} eye={eye} reset={int(i == 0)} center=0,0,0 "
                       f"origin={offset},0,0 offset={offset} far={far}")


class OfficeCut(unittest.TestCase):
    def test_jackson_prologue(self):
        before_ride = ((24000, 10), (10, 274), (1500, 138), (20000, 60))
        result = check(trace((*before_ride, (4800, 152), (24000, 15))), prologue=True)
        self.assertEqual(result["stages"][-2]["seconds"], 15.2)
        with self.assertRaisesRegex(ValueError, "stuck at far=4800"):
            check(trace((*before_ride, (4800, 231))), prologue=True)
        with self.assertRaisesRegex(ValueError, "expected far=1500"):
            check(trace(((24000, 10), (10, 275), (4800, 152))), prologue=True)

    def test_native_progression(self):
        result = check(trace())
        self.assertEqual([s.get("seconds") for s in result["stages"]], [None, 5, 25, None])
        self.assertEqual(result["skipped"], 0)

    def test_cut_and_worker_order(self):
        rows = list(trace(cuts=True))
        rows[0], rows[1] = rows[1], rows[0]
        rows.insert(1, "[101 8] unrelated draw far=115")
        self.assertEqual(check(rows)["skipped"], 3)

    def test_stuck_and_late_recovery(self):
        for end in (115, 5000):
            with self.subTest(end=end), self.assertRaisesRegex(ValueError, "stuck at far=30"):
                check(trace(((5000, 10), (30, 680), (end, 15))))

    def test_wrong_sequence_or_duration(self):
        for phases in (((30, 50), (5000, 20)), ((30, 15), (100, 250)),
                       ((30, 50), (100, 110)), ((30, 50), (100, 510))):
            with self.subTest(phases=phases), self.assertRaises(ValueError):
                check(trace(((5000, 10), *phases, (5000, 15))))

    def test_missing_or_wrong_eye(self):
        for field, replacement in (("far=100", "far=30"), ("eye=1", "eye=0"),
                                   ("frame=203", "frame=205"), ("offset=-0.01", "offset=0.01")):
            rows = list(trace())
            rows[201] = rows[201].replace(field, replacement)
            with self.subTest(field=field), self.assertRaises(ValueError):
                check(rows)
        rows = list(trace())
        del rows[201]
        with self.assertRaisesRegex(ValueError, "discontinuity"):
            check(rows)

    def test_need_both_bookends(self):
        with self.assertRaisesRegex(ValueError, "before the office"):
            check(trace(), first=2)
        with self.assertRaisesRegex(ValueError, "sustained car"):
            check(list(trace())[:-8])
        with self.assertRaisesRegex(ValueError, "did not sustain"):
            check(trace(((5000, 10), (30, 50), (100, 250), (5000, 2), (115, 10))))


if __name__ == "__main__":
    unittest.main()
