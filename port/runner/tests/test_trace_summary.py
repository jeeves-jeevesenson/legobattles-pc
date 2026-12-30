"""Check time units and separate gameplay from intermediate presentations."""

import io
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "linux"))
from summarize_trace import summarize

TRACE = """time_us,event,a,b,c
0,pass,0,0,0
1,audio,1000,2,1
2,main,12,0,0
5,companion,12,0,0
10002,extra,10,0,0
5002,extra,10,0,0
15002,main,14,0,0
16000,audio,700,3,1
16001,field_x,2560,1280,1000
16002,field_x,2560,1024,1000
33333,pass,2,0,0
40000,end,11,0,0
"""


class SummaryTest(unittest.TestCase):
    def test_separate_clocks(self):
        result = summarize(io.StringIO(TRACE))
        self.assertEqual(result["game_pass"]["per_second"], 30)
        self.assertEqual(result["main_sdl"]["per_second"], 200)
        self.assertEqual(result["main_sdl"]["interval_us"]["p99"], 5000)
        self.assertIsNone(result["companion_sdl"]["per_second"])
        self.assertEqual(result["audio_underrun_delta"], 1)
        self.assertEqual(result["field_magnification_x"], [2, 2.5])
        self.assertEqual(result["hud_settings"], [1])

    def test_display_stall(self):
        trace = TRACE.replace("40000,end,11", "34000,layout,12000,2,1\n"
                              "35000,draw_queue,1024,0,1\n40000,end,13")
        result = summarize(io.StringIO(trace))
        self.assertEqual(result["duration_us"]["layout"]["p99"], 12000)
        self.assertEqual(result["draw_underruns"], 1)
        self.assertIsNone(summarize(io.StringIO(TRACE))["draw_underruns"])

    def test_empty_entry_is_distinct_from_drain(self):
        template = """time_us,event,a,b,c
10,audio,0,0,0
20000,layout,12000,2,1
21000,draw_queue,{},0,1
22000,split,45000,0,0
23000,suspended,1,1,0
24000,end,5,0,0
"""
        empty, drained = [summarize(io.StringIO(template.format(n))) for n in (0, 1024)]
        self.assertEqual(empty["draw_underruns"], drained["draw_underruns"])
        self.assertEqual(empty["draw_gaps_on_empty_entry"], 1)
        self.assertEqual(drained["draw_gaps_on_empty_entry"], 0)
        self.assertEqual(drained["first_draw_gaps"][0]["before_frames"], 1024)
        self.assertTrue(drained["first_layouts"][0]["dual_active"])
        self.assertEqual(drained["audio_sample_span_us"], [10, 10])
        self.assertIsNone(drained["audio_underrun_delta"])
        self.assertEqual(drained["duration_us"]["split_swap"]["p99"], 45000)
        self.assertEqual(drained["motion_suspensions"]["cooldown"], 1)
        self.assertIsNone(drained["queue_frames"]["p50"])

    def test_window(self):
        result = summarize(io.StringIO(TRACE), 5002, 15002)
        self.assertEqual(result["main_sdl"]["events"], 2)
        self.assertIsNone(result["audio_underrun_delta"])

    def test_incomplete(self):
        for changed in (TRACE[:-17], TRACE.replace("end,11,0", "end,11,1"),
                        TRACE.replace("end,11", "end,12"), TRACE + "1,end,0,0,0\n"):
            with self.assertRaises(ValueError):
                summarize(io.StringIO(changed))

    def test_field_magnification_y(self):
        trace = """time_us,event,a,b,c
100,field_x,640,320,1000
200,field_y,540,240,1250
300,field_y,480,240,1250
400,field_y,540,240,1500
500,field_y,720,240,1500
600,end,5,0,0
"""
        full = summarize(io.StringIO(trace))
        self.assertEqual(full["field_magnification_x"], [2.0])
        self.assertEqual(full["field_magnification_y"], [2.0, 2.25, 3.0])
        self.assertEqual(full["hud_settings"], [1.0])

        unequal = summarize(io.StringIO(trace), 100, 300)
        self.assertEqual(unequal["field_magnification_x"], [2.0])
        self.assertEqual(unequal["field_magnification_y"], [2.25])
        self.assertEqual(unequal["hud_settings"], [1.0])

        windowed = summarize(io.StringIO(trace), 300, 500)
        self.assertEqual(windowed["field_magnification_x"], [])
        self.assertEqual(windowed["field_magnification_y"], [2.0, 2.25])
        self.assertEqual(windowed["hud_settings"], [])

        x_only = summarize(io.StringIO(trace), 100, 200)
        self.assertEqual(x_only["field_magnification_x"], [2.0])
        self.assertEqual(x_only["field_magnification_y"], [])

    def test_missing_vertical_samples(self):
        result = summarize(io.StringIO(TRACE))
        self.assertEqual(result["field_magnification_x"], [2, 2.5])
        self.assertEqual(result["field_magnification_y"], [])


if __name__ == "__main__":
    unittest.main()
