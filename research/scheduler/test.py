#!/usr/bin/env python3
"""Synthetic scheduler traces. No game, GPU or Wine required."""

from io import StringIO
import unittest

from summarize import analyze, camera_samples


HEADER = "frame,render,draw,outer,simulation,phase,context_dt,game_dt,game_time,other_time\n"


class TraceTests(unittest.TestCase):
    def test_pause(self):
        cameras = camera_samples(StringIO(
            "frame,event,slot,x,y,z,rx,ry,rz,zoom,aspect,v31\n"
            "1,prepared,0,0,0,0,1,0,0,1,1,0\n"
            "2,prepared,0,0,0,0,1,0,0,1,1,0\n"
            "2,prepared,1,1,0,0,1,0,0,1,1,0\n"
            "3,prepared,0,1,0,0,1,0,0,1,1,0\n"
        ))
        report = analyze(StringIO(
            HEADER +
            "1,1,1,1,0,6,0.03,0.03,100,100\n"
            "2,2,2,2,1,6,0,0,100,200\n"
            "3,3,3,3,1,6,0,0,100,300\n"
            "4,4,4,4,1,6,0.03,0.03,200,400\n"
        ), cameras)
        self.assertEqual(sum(report.errors.values()), 0)
        self.assertEqual(report.longest, 2)
        self.assertEqual(report.held["game clock stationary"], 2)
        self.assertEqual(report.held["other clock advanced"], 2)
        self.assertEqual(report.held["camera pairs"], 2)
        self.assertEqual(report.held["camera changed"], 1)

    def test_gaps_duplicates_and_truncated_tail(self):
        report = analyze(StringIO(
            HEADER +
            "1,1,1,1,0,6,0.03,0.03,100,100\n"
            "4,4,4,4,3,6,0,0,300,400\n"
            "4,4,4,4,3,6,0,0,300,400\n"
            "5,4,5,5,4,6,0,0.03,400,500\n"
            "6,6,6,6,5"
        ), {})
        self.assertEqual((report.frames, report.duplicates, report.adjacent), (3, 1, 1))
        self.assertEqual(report.errors["render"], 1)
        self.assertEqual(report.errors["simulation advance"], 1)
        self.assertEqual(report.errors["copied delta"], 1)
        self.assertEqual(report.longest, 0)


if __name__ == "__main__":
    unittest.main()
