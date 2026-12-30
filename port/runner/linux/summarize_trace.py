"""Summarize a complete desktop timing trace, optionally within a scene."""

import argparse
import bisect
import csv
import json
import math
from collections import defaultdict
from pathlib import Path

PREP_PHASES = ("setup", "wait_3d", "wait_high_res", "wide_map", "hud", "remaining")
LAYOUT_AUDIO_WINDOW_US = 250_000
FIELD_SCALE_CHANGE_LIMIT = 10


def percentiles(values):
    ordered = sorted(values)
    return {
        f"p{p}": ordered[math.ceil(p * len(ordered) / 100) - 1] if ordered else None
        for p in (50, 95, 99)
    }


def pacing(times):
    times = sorted(times)
    gaps = [b - a for a, b in zip(times, times[1:])]
    span = sum(gaps)
    return {
        "events": len(times),
        "per_second": round(len(gaps) * 1_000_000 / span, 2) if span else None,
        "interval_us": percentiles(gaps),
        "gaps_over_50_ms": sum(gap > 50_000 for gap in gaps),
    }


def press_to_main(press_times, main_times):
    ordered_main = sorted(main_times)
    latencies = []
    unpaired = 0
    for press_time in press_times:
        index = bisect.bisect_left(ordered_main, press_time)
        if index < len(ordered_main):
            latencies.append(ordered_main[index] - press_time)
        else:
            unpaired += 1
    return percentiles(latencies), unpaired


def layout_audio(layout_times, draws, window_us=LAYOUT_AUDIO_WINDOW_US):
    if not layout_times or not draws:
        return None
    ordered_layouts = sorted(layout_times)
    in_samples = 0
    in_underruns = 0
    out_samples = 0
    out_underruns = 0
    for draw_end, _, _, underruns in draws:
        index = bisect.bisect_right(ordered_layouts, draw_end) - 1
        if index >= 0 and draw_end - ordered_layouts[index] < window_us:
            in_samples += 1
            in_underruns += underruns
        else:
            out_samples += 1
            out_underruns += underruns
    return {
        "window_us": window_us,
        "within_window": {
            "draw_samples": in_samples,
            "draw_underruns": in_underruns,
        },
        "outside_window": {
            "draw_samples": out_samples,
            "draw_underruns": out_underruns,
        },
    }


def _axis_scale_changes(samples, ordered_layouts, limit):
    ordered_samples = sorted(samples, key=lambda row: row[0])
    count = 0
    first_changes = []
    prev = None
    layout_index = 0
    last_layout = None
    for t, displayed, guest, hud in ordered_samples:
        reset = False
        while layout_index < len(ordered_layouts) and ordered_layouts[layout_index] <= t:
            last_layout = ordered_layouts[layout_index]
            layout_index += 1
            reset = True
        if not reset and last_layout != t and prev is not None:
            prev_t, prev_displayed, prev_guest, prev_hud = prev
            if hud == prev_hud and prev_displayed * guest != displayed * prev_guest:
                count += 1
                if len(first_changes) < limit:
                    first_changes.append({
                        "from_us": prev_t,
                        "to_us": t,
                        "old_displayed": prev_displayed,
                        "old_guest": prev_guest,
                        "new_displayed": displayed,
                        "new_guest": guest,
                        "hud_setting": hud / 1000,
                    })
        prev = (t, displayed, guest, hud)
    return {
        "count": count,
        "first_changes": first_changes,
    }


def field_scale_changes(field_x, field_y, layout_times, limit=FIELD_SCALE_CHANGE_LIMIT):
    ordered_layouts = sorted(layout_times)
    return {
        "x": _axis_scale_changes(field_x, ordered_layouts, limit),
        "y": _axis_scale_changes(field_y, ordered_layouts, limit),
    }


def summarize(stream, start=0, stop=None):
    if start < 0 or (stop is not None and stop <= start):
        raise ValueError("Expected a positive time range")
    rows = csv.reader(stream)
    if next(rows, []) != ["time_us", "event", "a", "b", "c"]:
        raise ValueError("Invalid trace header")
    events = defaultdict(list)
    count = 0
    for tick, name, a, b, c in rows:
        t, x, y, z = map(int, (tick, a, b, c))
        if name == "end":
            if y or x != count or next(rows, None) is not None:
                raise ValueError("Overflow or inconsistent event count")
            break
        count += 1
        if t >= start and (stop is None or t < stop):
            events[name].append((t, x, y, z))
    else:
        raise ValueError("Missing end marker")
    if not events:
        raise ValueError("No events within requested range")

    def times(*names):
        return [row[0] for name in names for row in events[name]]

    audio = sorted(events["audio"], key=lambda row: row[0])
    draws = events["draw_queue"]
    gaps = sorted(row for row in draws if row[3])
    layouts = sorted(events["layout"])
    prep_by_phase = [[] for _ in PREP_PHASES]
    unknown_prep_events = 0
    for _, phase, duration, _ in events["prep"]:
        if 0 <= phase < len(PREP_PHASES):
            prep_by_phase[phase].append(duration)
        else:
            unknown_prep_events += 1
    press_to_main_us, unpaired_presses = press_to_main(times("press"), times("main"))
    return {
        "game_pass": pacing(times("pass")),
        "main_sdl": pacing(times("main", "extra")),
        "companion_sdl": pacing(times("companion")),
        "extra_submissions": len(events["extra"]),
        "alternate_split_submissions": len(events["split"]),
        "missed_motion_steps": sum(row[1] for row in events["skipped"]),
        "audio_underrun_delta": audio[-1][2] - audio[0][2] if len(audio) > 1 else None,
        "audio_sample_span_us": [audio[0][0], audio[-1][0]] if audio else None,
        "draw_underruns": sum(row[3] for row in gaps) if draws else None,
        "draw_samples": len(draws),
        "draw_gaps_on_empty_entry": sum(row[3] for row in gaps if not row[1]) if draws else None,
        "first_draw_gaps": [
            {"end_us": t, "before_frames": x, "after_frames": y, "underruns": z}
            for t, x, y, z in gaps[:10]
        ],
        "layout_applications": len(layouts),
        "first_layouts": [
            {"end_us": t, "duration_us": x, "mode": y, "dual_active": bool(z)}
            for t, x, y, z in layouts[:10]
        ],
        "layout_audio": layout_audio(times("layout"), draws),
        "motion_suspensions": {
            name: sum(bool(row[col]) for row in events["suspended"])
            for col, name in enumerate(("low_queue", "cooldown", "unpaired"), 1)
        },
        "queue_frames": percentiles(row[1] for row in audio if row[3]),
        "model_scales": sorted({row[3] for row in events["render"]}),
        "field_magnification_x": sorted({round(w / gw, 4) for _, w, gw, _ in events["field_x"]}),
        "field_magnification_y": sorted({round(h / gh, 4) for _, h, gh, _ in events["field_y"]}),
        "hud_settings": sorted({v / 1000 for _, _, _, v in events["field_x"]}),
        "field_scale_changes": field_scale_changes(
            events["field_x"], events["field_y"], times("layout")
        ),
        "duration_us": {
            label: percentiles(row[col] for row in events[name])
            for label, name, col in (
                ("host_emu", "host", 1), ("host_composite", "host", 2),
                ("layout", "layout", 1), ("rows", "rows", 1), ("upload", "render", 1), ("draw", "render", 2),
                ("main_swap", "main", 1), ("extra_swap", "extra", 1),
                ("companion_swap", "companion", 1), ("split_swap", "split", 1),
                ("late", "late", 1),
            )
        },
        "prep_us": {
            name: percentiles(values)
            for name, values in zip(PREP_PHASES, prep_by_phase)
        },
        "unknown_prep_events": unknown_prep_events,
        "press_to_main_us": press_to_main_us,
        "unpaired_presses": unpaired_presses,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--start", type=float, default=0, help="start in seconds, inclusive")
    parser.add_argument("--stop", type=float, help="stop in seconds, exclusive")
    args = parser.parse_args()
    try:
        with args.trace.open(newline="", encoding="utf-8") as stream:
            report = summarize(stream, round(args.start * 1e6),
                               None if args.stop is None else round(args.stop * 1e6))
    except (OSError, ValueError, OverflowError, csv.Error, ZeroDivisionError) as exc:
        parser.error(str(exc))
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
