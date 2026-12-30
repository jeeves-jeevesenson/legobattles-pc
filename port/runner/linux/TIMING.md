# Desktop timing captures

Use the [isolated run procedure](README.md#isolated-campaign-runs). Set
`LB_FRAME_TRACE=1` for one test launch, reproduce the scene and quit normally.
The opt-in recorder allocates up to 262,144 events (10 MiB on x86-64).
It writes a private `lb-frames-XXXXXX.csv` in the working directory after
the compositor stops and saves flush. A crash loses the buffer. No audio
callback writes to it. No key values, text, cursor coordinates or profile
data are recorded. Keep timing captures private.

The default path does not allocate a buffer or open a file. Run paired
tests with tracing off and on before relying on small differences. Keep
power, rules, resolution, model scale and camera motion identical. Record
the build digest, and never substitute a virtual refresh override for a
physical measurement.

In normal play, `stderr` logs `[lb_smooth] audio gaps N, longest M ms;
pictures P, late L, longest K ms` every 30 seconds of real time across
battles, menus and cutscenes. A late picture means an interval over 25 ms
between two regular pictures; extra pictures drawn between game steps are
not counted. An audio gap records only a dry software queue in consecutive
callbacks and is no proof of what was heard.

## Compare a scene

From the repository root, select a time window in seconds. Omit both flags
to summarize the whole capture.

```sh
python3 port/runner/linux/summarize_trace.py "$capture" --start 120 --stop 180
```

The JSON summary uses nearest-rank percentiles. Each event rate covers the
span from its first to last sample in the selected window. A single event
has no rate. The audio delta spans the first and last recorded queue samples.
A gap over 50 ms can be intentional in a static scene. Keep loading screens
and inactive windows out of a sustained motion comparison.

## Schema

Each row contains `time_us,event,a,b,c`. Sort by monotonic microseconds
since interactive startup. Worker and frontend events can overlap and land
in adjacent slots out of time order. Missing measurements are unknown.
Use intervals between successive events of interest within the same scene.

| Event | a | b | c |
| --- | --- | --- | --- |
| pass | guest VBlank counter at game loop completion | | |
| host | frontend emulation phase, µs | composite setup and wait, µs | turbo flag |
| prep | phase index | phase duration, µs | |
| rows | parallel composite elapsed time, µs | | |
| render | frontend upload phase, µs | draw phase, µs | selected 3D model scale |
| main, extra | normal or intermediate main SDL present duration, µs | | |
| companion | secondary SDL present duration, µs | | |
| split | alternate split renderer present duration, µs | | |
| layout | time applying a dirty layout, µs | resulting mode (0 window, 1 full, 2 dual) | dual active |
| draw_queue | queued frames before screen rendering | queued frames after rendering | underruns during interval |
| audio | queued audio frames after drain | cumulative underruns | device started |
| late | µs past target before pacing wait | | |
| skipped | intermediate steps skipped by the scheduling loop | | |
| suspended | low queue | post-underrun cooldown | unpaired updates |
| field_x, field_y | displayed field width or height | corresponding guest dimension | HUD setting × 1,000 |
| press | SDL key or mouse button down dequeued | | |
| end | recorded events | overflow count | |

Prep indices 0–5 cover initial setup, 3D wait, high-resolution wait, wide
map preparation, HUD and remaining preparation. Rows combine terrain and
sprite work. The draw phase can include a companion swap. These overlapping
wall times cannot be summed to calculate CPU or GPU utilization.

Combine main and extra timestamps for SDL submission intervals. They say
nothing about physical scanout or how many distinct poses were drawn.
Time from a press to the next main submission is only a scheduling proxy.
The event could be consumed by a menu or have no visible effect. Discard
captures with a missing end marker or overflow for full-run comparisons.

When investigating a transition, compare `draw_queue` to the preceding
`layout`, `main` and `companion` events. Queue measurements bracket the
entire screen rendering call, only with active audio. An underrun here
identifies a time window, not which operation caused it. Each snapshot reads both
queue depth and underruns under the same device lock. Tracing samples once
after drain with a device and twice more around a draw with active audio.
Measure the overhead separately. Draw intervals are assigned to the time
they end. Avoid cutting a scene window through the middle of a transition.

The summary includes the first ten layout applications and first ten draw
intervals with software underruns in the selected window. An application can
reapply the same mode. Compare timestamps and queue depths before inferring
a cause. An empty queue at draw entry means there was already no reserve.
The audio counter covers only `audio_sample_span_us`. Its delta and the
draw totals can overlap and must be read separately. Device or PipeWire
dropouts can occur even when the software queue has data. Motion suspension
flags may overlap. Alternate split swaps have their own duration statistics.

The summary reports `field_magnification_x` from `field_x` and
`field_magnification_y` from `field_y` as two independent, sorted sets of
unique displayed-to-guest ratios (rounded to four decimal places) within the
selected window, while `hud_settings` is taken from `field_x` only. Either
list is empty (`[]`) when its events are absent from the capture or outside
the window; missing samples are unknown and do not imply that the axes match
or stayed constant.

Because these summaries deduplicate ratios and discard timestamps, counts and
axis pairing, entries at the same index in `field_magnification_x` and
`field_magnification_y` need not come from the same frame. They also measure
only displayed field scaling and the configured HUD setting, not rendered HUD
dimensions, element positions or pointer mapping. Use them to spot unexpected
scale changes or unequal axes within a window, then inspect raw timestamped
`field_x`/`field_y` rows and rendered HUD geometry before diagnosing HUD
drift.

The summary reports `prep` phase durations (column `b`, in µs) within the
selected window under `prep_us` with keys `setup`, `wait_3d`, `wait_high_res`,
`wide_map`, `hud` and `remaining` for phase indices `0` through `5`, in that
order. Each phase reports nearest-rank `p50`, `p95` and `p99` percentiles, or
`null` percentiles when no samples for that phase fall in the window. Any
`prep` row in the window with a phase index outside `0`–`5` is ignored in
`prep_us` and counted in `unknown_prep_events`. Do not sum per-phase
percentiles to estimate total preparation time.

The summary reports `press_to_main_us` (nearest-rank `p50`, `p95` and `p99`
percentiles, or `null` percentiles when no presses are paired) and
`unpaired_presses` for `press` events within the selected window. Each `press`
is paired with the first normal `main` SDL submission at or after its timestamp
within that same window; multiple presses may share a `main` submission, and
`extra`, `companion` and `split` submissions are not used. Presses with no
normal `main` submission at or after them in the window are counted in
`unpaired_presses`. This measures only software scheduling between dequeuing a
press and the next normal main SDL submission and cannot prove visual or
scanout latency, whether gameplay consumed the input, or whether anything
changed on screen.

The summary reports `layout_audio` within the selected scene when both
`layout` and `draw_queue` events are present in that scene, or `null` when
either is absent. It records `window_us` (`250000`) and partitions
`draw_queue` sample counts (`draw_samples`) and software underrun totals
(sum of column `c`, `draw_underruns`) into `within_window` and
`outside_window` based on whether each draw's end timestamp falls in
`[layout_end, layout_end + 250000)` for any `layout` event in the same
selected scene. Overlapping layout windows count each `draw_queue` sample
and its underruns once. This grouping shows temporal association only and
does not establish causation; `layout` events include reapplications of the
same mode, missing observations are unknown, and software draw-queue counts
cannot establish physical audio quality or rule out device or PipeWire
dropouts.

The summary reports `field_scale_changes` with independent `x` (`field_x`) and
`y` (`field_y`) entries within the selected scene; `x` and `y` samples are
never paired. Each axis reports total `count` and `first_changes` (up to the
first ten changes in chronological order), with `from_us`, `to_us`,
`old_displayed`, `old_guest`, `new_displayed`, `new_guest` and `hud_setting`
(`c / 1000`). On each axis, samples in the selected window are sorted stably
by `time_us` (no cross-scene pairs) and adjacent samples are compared only
when they share the same HUD setting and no `layout` application in the
selected scene falls between them or at the later timestamp, resetting
comparison at each layout. Ratios are compared exactly by cross-multiplying
displayed and guest dimensions so equivalent ratios are ignored; a missing
axis reports `count` `0` and `[]` and remains unknown. This only narrows down
which timestamps to inspect for actual control and HUD bounds; it cannot
measure HUD size drift, control bounds or click drift itself.
