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

    def test_prep_phases_and_unknown_indices(self):
        rows = ["time_us,event,a,b,c"]
        durations = [((i * 7) % 20 + 1) * 10 for i in range(20)]
        for i, dur in enumerate(durations):
            rows.append(f"{100 + i * 10},prep,0,{dur},999")
        rows.extend([
            "500,prep,1,250,0",
            "510,prep,3,400,0",
            "520,prep,3,100,0",
            "530,prep,4,75,0",
            "540,prep,5,600,0",
            "550,prep,5,300,0",
            "560,prep,-1,9999,0",
            "570,prep,6,8888,0",
            "580,prep,42,7777,0",
        ])
        rows.append(f"600,end,{len(rows) - 1},0,0")
        trace = "\n".join(rows) + "\n"

        result = summarize(io.StringIO(trace))
        self.assertEqual(
            list(result["prep_us"]),
            ["setup", "wait_3d", "wait_high_res", "wide_map", "hud", "remaining"],
        )
        self.assertEqual(result["prep_us"]["setup"], {"p50": 100, "p95": 190, "p99": 200})
        self.assertEqual(result["prep_us"]["wait_3d"], {"p50": 250, "p95": 250, "p99": 250})
        self.assertEqual(result["prep_us"]["wait_high_res"], {"p50": None, "p95": None, "p99": None})
        self.assertEqual(result["prep_us"]["wide_map"], {"p50": 100, "p95": 400, "p99": 400})
        self.assertEqual(result["prep_us"]["hud"], {"p50": 75, "p95": 75, "p99": 75})
        self.assertEqual(result["prep_us"]["remaining"], {"p50": 300, "p95": 600, "p99": 600})
        self.assertEqual(result["unknown_prep_events"], 3)

    def test_prep_time_window_and_missing(self):
        empty = summarize(io.StringIO(TRACE))
        self.assertEqual(
            empty["prep_us"],
            {
                phase: {"p50": None, "p95": None, "p99": None}
                for phase in ("setup", "wait_3d", "wait_high_res", "wide_map", "hud", "remaining")
            },
        )
        self.assertEqual(empty["unknown_prep_events"], 0)

        trace = """time_us,event,a,b,c
100,prep,0,10,0
200,prep,2,200,0
250,prep,2,50,0
300,prep,5,300,0
350,prep,9,900,0
400,prep,5,500,0
450,prep,-2,800,0
500,end,7,0,0
"""
        full = summarize(io.StringIO(trace))
        self.assertEqual(full["prep_us"]["setup"], {"p50": 10, "p95": 10, "p99": 10})
        self.assertEqual(full["prep_us"]["wait_high_res"], {"p50": 50, "p95": 200, "p99": 200})
        self.assertEqual(full["prep_us"]["remaining"], {"p50": 300, "p95": 500, "p99": 500})
        self.assertEqual(full["unknown_prep_events"], 2)

        window = summarize(io.StringIO(trace), 200, 400)
        self.assertEqual(window["prep_us"]["setup"], {"p50": None, "p95": None, "p99": None})
        self.assertEqual(window["prep_us"]["wait_3d"], {"p50": None, "p95": None, "p99": None})
        self.assertEqual(window["prep_us"]["wait_high_res"], {"p50": 50, "p95": 200, "p99": 200})
        self.assertEqual(window["prep_us"]["wide_map"], {"p50": None, "p95": None, "p99": None})
        self.assertEqual(window["prep_us"]["hud"], {"p50": None, "p95": None, "p99": None})
        self.assertEqual(window["prep_us"]["remaining"], {"p50": 300, "p95": 300, "p99": 300})
        self.assertEqual(window["unknown_prep_events"], 1)

        known_only = summarize(io.StringIO(trace), 100, 350)
        self.assertEqual(known_only["prep_us"]["setup"], {"p50": 10, "p95": 10, "p99": 10})
        self.assertEqual(known_only["prep_us"]["remaining"], {"p50": 300, "p95": 300, "p99": 300})
        self.assertEqual(known_only["unknown_prep_events"], 0)

    def test_press_to_main_matching_and_non_main_ignored(self):
        trace = """time_us,event,a,b,c
500,main,10,0,0
100,press,0,0,0
120,extra,10,0,0
130,companion,10,0,0
140,split,10,0,0
250,main,10,0,0
150,press,0,0,0
250,press,0,0,0
400,press,0,0,0
600,press,0,0,0
650,extra,10,0,0
700,companion,10,0,0
750,split,10,0,0
800,end,13,0,0
"""
        result = summarize(io.StringIO(trace))
        self.assertEqual(result["press_to_main_us"], {"p50": 100, "p95": 150, "p99": 150})
        self.assertEqual(result["unpaired_presses"], 1)
        self.assertEqual(result["extra_submissions"], 2)
        self.assertEqual(result["alternate_split_submissions"], 2)
        self.assertEqual(result["main_sdl"]["events"], 4)
        self.assertEqual(result["companion_sdl"]["events"], 2)

        rows = ["time_us,event,a,b,c"]
        for i in range(20):
            delta = ((i * 7) % 20 + 1) * 100
            main_t = (i + 1) * 5000
            rows.append(f"{main_t},main,10,0,0")
            rows.append(f"{main_t - delta},press,0,0,0")
        rows.append(f"200000,end,{len(rows) - 1},0,0")
        ordered = summarize(io.StringIO("\n".join(rows) + "\n"))
        self.assertEqual(ordered["press_to_main_us"], {"p50": 1000, "p95": 1900, "p99": 2000})
        self.assertEqual(ordered["unpaired_presses"], 0)

    def test_press_to_main_missing_frames_and_empty(self):
        empty = summarize(io.StringIO(TRACE))
        self.assertEqual(empty["press_to_main_us"], {"p50": None, "p95": None, "p99": None})
        self.assertEqual(empty["unpaired_presses"], 0)

        trace = """time_us,event,a,b,c
100,pass,0,0,0
150,press,0,0,0
200,extra,10,0,0
250,companion,10,0,0
300,press,0,0,0
350,split,10,0,0
400,end,6,0,0
"""
        missing = summarize(io.StringIO(trace))
        self.assertEqual(missing["press_to_main_us"], {"p50": None, "p95": None, "p99": None})
        self.assertEqual(missing["unpaired_presses"], 2)

    def test_press_to_main_window_boundaries(self):
        trace = """time_us,event,a,b,c
99,press,0,0,0
100,press,0,0,0
100,main,10,0,0
150,press,0,0,0
200,main,10,0,0
250,press,0,0,0
300,main,10,0,0
300,press,0,0,0
400,main,10,0,0
500,end,9,0,0
"""
        full = summarize(io.StringIO(trace))
        self.assertEqual(full["press_to_main_us"], {"p50": 1, "p95": 50, "p99": 50})
        self.assertEqual(full["unpaired_presses"], 0)

        window = summarize(io.StringIO(trace), 100, 300)
        self.assertEqual(window["press_to_main_us"], {"p50": 0, "p95": 50, "p99": 50})
        self.assertEqual(window["unpaired_presses"], 1)

        cut_before_main = summarize(io.StringIO(trace), 101, 200)
        self.assertEqual(
            cut_before_main["press_to_main_us"], {"p50": None, "p95": None, "p99": None}
        )
        self.assertEqual(cut_before_main["unpaired_presses"], 1)

        includes_main = summarize(io.StringIO(trace), 101, 201)
        self.assertEqual(includes_main["press_to_main_us"], {"p50": 50, "p95": 50, "p99": 50})
        self.assertEqual(includes_main["unpaired_presses"], 0)

        at_stop_start = summarize(io.StringIO(trace), 300, 400)
        self.assertEqual(at_stop_start["press_to_main_us"], {"p50": 0, "p95": 0, "p99": 0})
        self.assertEqual(at_stop_start["unpaired_presses"], 0)

    def test_layout_audio_boundaries_and_overlaps(self):
        trace = """time_us,event,a,b,c
999999,draw_queue,512,512,2
1000000,layout,5000,2,1
1000000,draw_queue,512,256,1
1100000,layout,4000,2,1
1100000,layout,3000,2,1
1150000,draw_queue,512,0,3
1250000,draw_queue,512,512,0
1349999,draw_queue,512,0,4
1350000,draw_queue,512,0,5
1999999,draw_queue,512,512,0
2000000,layout,6000,1,0
2249999,draw_queue,512,512,0
2250000,draw_queue,512,0,1
3000000,end,13,0,0
"""
        result = summarize(io.StringIO(trace))
        self.assertEqual(
            result["layout_audio"],
            {
                "window_us": 250_000,
                "within_window": {"draw_samples": 5, "draw_underruns": 8},
                "outside_window": {"draw_samples": 4, "draw_underruns": 8},
            },
        )
        self.assertEqual(result["draw_samples"], 9)
        self.assertEqual(result["draw_underruns"], 16)
        self.assertEqual(result["layout_applications"], 4)

    def test_layout_audio_unordered_rows(self):
        trace = """time_us,event,a,b,c
1350000,draw_queue,512,0,5
2000000,layout,6000,1,0
1150000,draw_queue,512,0,3
1000000,draw_queue,512,256,1
1100000,layout,4000,2,1
999999,draw_queue,512,512,2
2250000,draw_queue,512,0,1
1000000,layout,5000,2,1
1349999,draw_queue,512,0,4
2249999,draw_queue,512,512,0
1250000,draw_queue,512,512,0
1999999,draw_queue,512,512,0
1100000,layout,3000,2,1
3000000,end,13,0,0
"""
        result = summarize(io.StringIO(trace))
        self.assertEqual(
            result["layout_audio"],
            {
                "window_us": 250_000,
                "within_window": {"draw_samples": 5, "draw_underruns": 8},
                "outside_window": {"draw_samples": 4, "draw_underruns": 8},
            },
        )

        rows = ["time_us,event,a,b,c"]
        for i in range(200):
            slot = (i * 37) % 200
            base = slot * 1_000_000
            rows.append(f"{base + 500_000},draw_queue,512,0,2")
            rows.append(f"{base + 100_000},draw_queue,512,0,1")
            rows.append(f"{base},layout,5000,2,1")
        rows.append(f"300000000,end,{len(rows) - 1},0,0")
        bulk = summarize(io.StringIO("\n".join(rows) + "\n"))
        self.assertEqual(
            bulk["layout_audio"],
            {
                "window_us": 250_000,
                "within_window": {"draw_samples": 200, "draw_underruns": 200},
                "outside_window": {"draw_samples": 200, "draw_underruns": 400},
            },
        )

    def test_layout_audio_missing_data(self):
        self.assertIsNone(summarize(io.StringIO(TRACE))["layout_audio"])

        layout_only = """time_us,event,a,b,c
1000,pass,0,0,0
2000,layout,5000,2,1
3000,end,2,0,0
"""
        layout_only_result = summarize(io.StringIO(layout_only))
        self.assertEqual(layout_only_result["layout_applications"], 1)
        self.assertEqual(layout_only_result["draw_samples"], 0)
        self.assertIsNone(layout_only_result["layout_audio"])

        draw_only = """time_us,event,a,b,c
1000,pass,0,0,0
2000,draw_queue,512,0,2
3000,end,2,0,0
"""
        draw_only_result = summarize(io.StringIO(draw_only))
        self.assertEqual(draw_only_result["layout_applications"], 0)
        self.assertEqual(draw_only_result["draw_samples"], 1)
        self.assertEqual(draw_only_result["draw_underruns"], 2)
        self.assertIsNone(draw_only_result["layout_audio"])

        zero_underruns = """time_us,event,a,b,c
1000,layout,5000,2,1
2000,draw_queue,512,512,0
300000,draw_queue,512,512,0
400000,end,3,0,0
"""
        zero_result = summarize(io.StringIO(zero_underruns))
        self.assertEqual(
            zero_result["layout_audio"],
            {
                "window_us": 250_000,
                "within_window": {"draw_samples": 1, "draw_underruns": 0},
                "outside_window": {"draw_samples": 1, "draw_underruns": 0},
            },
        )

    def test_layout_audio_scene_limits(self):
        trace = """time_us,event,a,b,c
100000,layout,5000,2,1
150000,draw_queue,512,0,1
200000,draw_queue,512,0,2
500000,layout,5000,1,0
600000,draw_queue,512,0,3
700000,draw_queue,512,0,4
800000,layout,5000,2,1
900000,end,7,0,0
"""
        scene = summarize(io.StringIO(trace), 200_000, 700_000)
        self.assertEqual(
            scene["layout_audio"],
            {
                "window_us": 250_000,
                "within_window": {"draw_samples": 1, "draw_underruns": 3},
                "outside_window": {"draw_samples": 1, "draw_underruns": 2},
            },
        )

        no_layout_in_scene = summarize(io.StringIO(trace), 200_000, 500_000)
        self.assertEqual(no_layout_in_scene["layout_applications"], 0)
        self.assertEqual(no_layout_in_scene["draw_samples"], 1)
        self.assertIsNone(no_layout_in_scene["layout_audio"])

        no_draw_in_scene = summarize(io.StringIO(trace), 500_000, 600_000)
        self.assertEqual(no_draw_in_scene["layout_applications"], 1)
        self.assertEqual(no_draw_in_scene["draw_samples"], 0)
        self.assertIsNone(no_draw_in_scene["layout_audio"])

        all_in_window = summarize(io.StringIO(trace), 100_000, 700_001)
        self.assertEqual(
            all_in_window["layout_audio"],
            {
                "window_us": 250_000,
                "within_window": {"draw_samples": 4, "draw_underruns": 10},
                "outside_window": {"draw_samples": 0, "draw_underruns": 0},
            },
        )

    def test_field_scale_changes_unsorted_hud_and_ratios(self):
        trace = """time_us,event,a,b,c
300,field_x,1280,640,1000
100,field_x,2560,1280,1000
100,field_x,2560,1024,1000
200,field_x,2560,1280,1000
400,field_x,2560,800,1250
500,field_x,100001,50000,1250
600,field_x,100002,50000,1250
700,field_x,2560,1280,1000
250,field_y,1080,540,1000
150,field_y,1080,480,1000
800,end,10,0,0
"""
        result = summarize(io.StringIO(trace))
        self.assertEqual(
            result["field_scale_changes"],
            {
                "x": {
                    "count": 4,
                    "first_changes": [
                        {
                            "from_us": 100,
                            "to_us": 100,
                            "old_displayed": 2560,
                            "old_guest": 1280,
                            "new_displayed": 2560,
                            "new_guest": 1024,
                            "hud_setting": 1.0,
                        },
                        {
                            "from_us": 100,
                            "to_us": 200,
                            "old_displayed": 2560,
                            "old_guest": 1024,
                            "new_displayed": 2560,
                            "new_guest": 1280,
                            "hud_setting": 1.0,
                        },
                        {
                            "from_us": 400,
                            "to_us": 500,
                            "old_displayed": 2560,
                            "old_guest": 800,
                            "new_displayed": 100001,
                            "new_guest": 50000,
                            "hud_setting": 1.25,
                        },
                        {
                            "from_us": 500,
                            "to_us": 600,
                            "old_displayed": 100001,
                            "old_guest": 50000,
                            "new_displayed": 100002,
                            "new_guest": 50000,
                            "hud_setting": 1.25,
                        },
                    ],
                },
                "y": {
                    "count": 1,
                    "first_changes": [
                        {
                            "from_us": 150,
                            "to_us": 250,
                            "old_displayed": 1080,
                            "old_guest": 480,
                            "new_displayed": 1080,
                            "new_guest": 540,
                            "hud_setting": 1.0,
                        }
                    ],
                },
            },
        )

    def test_field_scale_changes_layout_boundaries(self):
        trace = """time_us,event,a,b,c
500,layout,4000,2,1
100,layout,5000,2,1
100,field_x,2560,1280,1000
200,field_x,2560,1024,1000
300,layout,5000,1,0
350,layout,5000,2,1
400,field_x,2560,800,1000
500,field_x,2560,640,1000
600,field_x,2560,1280,1000
700,field_x,2560,1024,1000
700,layout,3000,2,1
700,field_x,2560,800,1000
800,field_x,2560,640,1000
900,layout,5000,1,0
150,field_y,1080,540,1000
250,field_y,1080,480,1000
450,field_y,1080,360,1000
1000,end,17,0,0
"""
        result = summarize(io.StringIO(trace))
        self.assertEqual(
            result["field_scale_changes"],
            {
                "x": {
                    "count": 3,
                    "first_changes": [
                        {
                            "from_us": 100,
                            "to_us": 200,
                            "old_displayed": 2560,
                            "old_guest": 1280,
                            "new_displayed": 2560,
                            "new_guest": 1024,
                            "hud_setting": 1.0,
                        },
                        {
                            "from_us": 500,
                            "to_us": 600,
                            "old_displayed": 2560,
                            "old_guest": 640,
                            "new_displayed": 2560,
                            "new_guest": 1280,
                            "hud_setting": 1.0,
                        },
                        {
                            "from_us": 700,
                            "to_us": 800,
                            "old_displayed": 2560,
                            "old_guest": 800,
                            "new_displayed": 2560,
                            "new_guest": 640,
                            "hud_setting": 1.0,
                        },
                    ],
                },
                "y": {
                    "count": 1,
                    "first_changes": [
                        {
                            "from_us": 150,
                            "to_us": 250,
                            "old_displayed": 1080,
                            "old_guest": 540,
                            "new_displayed": 1080,
                            "new_guest": 480,
                            "hud_setting": 1.0,
                        }
                    ],
                },
            },
        )

    def test_field_scale_changes_missing_axis_and_cutoff(self):
        trace_result = summarize(io.StringIO(TRACE))
        self.assertEqual(
            trace_result["field_scale_changes"],
            {
                "x": {
                    "count": 1,
                    "first_changes": [
                        {
                            "from_us": 16001,
                            "to_us": 16002,
                            "old_displayed": 2560,
                            "old_guest": 1280,
                            "new_displayed": 2560,
                            "new_guest": 1024,
                            "hud_setting": 1.0,
                        }
                    ],
                },
                "y": {"count": 0, "first_changes": []},
            },
        )

        no_fields = """time_us,event,a,b,c
100,pass,0,0,0
200,end,1,0,0
"""
        self.assertEqual(
            summarize(io.StringIO(no_fields))["field_scale_changes"],
            {
                "x": {"count": 0, "first_changes": []},
                "y": {"count": 0, "first_changes": []},
            },
        )

        window_trace = """time_us,event,a,b,c
99,field_y,1080,540,1000
100,field_y,1080,480,1000
200,field_y,1080,360,1000
300,field_y,1080,270,1000
400,end,4,0,0
"""
        scene = summarize(io.StringIO(window_trace), 100, 300)
        self.assertEqual(
            scene["field_scale_changes"],
            {
                "x": {"count": 0, "first_changes": []},
                "y": {
                    "count": 1,
                    "first_changes": [
                        {
                            "from_us": 100,
                            "to_us": 200,
                            "old_displayed": 1080,
                            "old_guest": 480,
                            "new_displayed": 1080,
                            "new_guest": 360,
                            "hud_setting": 1.0,
                        }
                    ],
                },
            },
        )

        single_sample_scene = summarize(io.StringIO(window_trace), 100, 200)
        self.assertEqual(
            single_sample_scene["field_scale_changes"],
            {
                "x": {"count": 0, "first_changes": []},
                "y": {"count": 0, "first_changes": []},
            },
        )

    def test_field_scale_changes_ten_item_limit(self):
        rows = ["time_us,event,a,b,c"]
        for i in reversed(range(13)):
            rows.append(f"{1000 + i * 100},field_x,2560,{1280 - i * 40},1000")
        for i in reversed(range(12)):
            rows.append(f"{2000 + i * 100},field_y,1080,{540 - i * 20},1500")
        rows.append(f"5000,end,{len(rows) - 1},0,0")
        result = summarize(io.StringIO("\n".join(rows) + "\n"))

        x_changes = result["field_scale_changes"]["x"]
        self.assertEqual(x_changes["count"], 12)
        self.assertEqual(len(x_changes["first_changes"]), 10)
        self.assertEqual(
            x_changes["first_changes"][0],
            {
                "from_us": 1000,
                "to_us": 1100,
                "old_displayed": 2560,
                "old_guest": 1280,
                "new_displayed": 2560,
                "new_guest": 1240,
                "hud_setting": 1.0,
            },
        )
        self.assertEqual(
            x_changes["first_changes"][-1],
            {
                "from_us": 1900,
                "to_us": 2000,
                "old_displayed": 2560,
                "old_guest": 920,
                "new_displayed": 2560,
                "new_guest": 880,
                "hud_setting": 1.0,
            },
        )

        y_changes = result["field_scale_changes"]["y"]
        self.assertEqual(y_changes["count"], 11)
        self.assertEqual(len(y_changes["first_changes"]), 10)
        self.assertEqual(
            y_changes["first_changes"][0],
            {
                "from_us": 2000,
                "to_us": 2100,
                "old_displayed": 1080,
                "old_guest": 540,
                "new_displayed": 1080,
                "new_guest": 520,
                "hud_setting": 1.5,
            },
        )
        self.assertEqual(
            y_changes["first_changes"][-1],
            {
                "from_us": 2900,
                "to_us": 3000,
                "old_displayed": 1080,
                "old_guest": 360,
                "new_displayed": 1080,
                "new_guest": 340,
                "hud_setting": 1.5,
            },
        )


if __name__ == "__main__":
    unittest.main()
