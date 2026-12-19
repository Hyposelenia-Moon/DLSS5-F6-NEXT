# SPDX-License-Identifier: GPL-3.0-or-later
import unittest
from hdr_trace import inspect


class Order(unittest.TestCase):
    def test_order(self):
        lines = ["F6 HDR calls pid=3 frame=10 generation=1 events=Bloom,LUT2,LUT1,LUT0,SR,SR_OK,UI",
                 "F6 HDR calls pid=9 frame=1 generation=4 events=EMPTY",
                 "F6 HDR calls pid=3 frame=11 generation=1 events=MarkerA,Video"]
        result = inspect(lines, 3)
        self.assertFalse(result["issues"] or result["missingAcrossCapture"])
        self.assertEqual(len(result["frames"]), 2)
        self.assertTrue(inspect(lines, 99)["issues"])

    def test_reject(self):
        first = "F6 HDR calls pid=3 frame=1 generation=7 events=MarkerB"
        for events in ("TRUNCATED", "Video", "EMPTY", "SR_OK", "SR", "SR,SR_FAILED", "SR,SR,SR_OK"):
            with self.subTest(events=events):
                self.assertTrue(inspect([first, f"F6 HDR calls pid=3 frame=2 generation=7 events={events}"], 3)["issues"])
        self.assertTrue(inspect([first, first], 3)["issues"])
