# LEGO Battles desktop backlog

**Proposed · 29 December 2026 · Linux desktop first**

The first milestone is a long, busy battle at 1440p with responsive controls,
stable audio and consistent frame times. Keep the simulation at **30 Hz** at
normal speed. Protect the campaign save and the original pixel art. New content
can wait until this works reliably.

## What counts as a frame?

- **Simulation** advances orders, combat, visibility and objectives. At 30 Hz
  each update represents about 33.33 ms of game time.
- **Independent rendering** samples scene state on a display clock. Aim to
  redraw the camera, pointer, selection and moving units at display rate.
  Unit positions may interpolate between known states. Preserve authored poses
  and the instant a unit becomes visible.
- **Presentation** submits an image to SDL. F9 counts main-window submissions.
  Track repeated images, reconstructed images, scene redraws and actual display
  timing separately. A still scene can sleep. A 15 fps movie can stay 15 fps.

## Starting evidence

The reference machine is an Alienware 17 R4 on Arch Linux, i7-7820HK
(4 cores, 8 threads), GTX 1080 Mobile (8 GiB), 31 GiB usable RAM. Both screens
are 2560 × 1440. The external screen runs at 165 Hz and the internal at 60.03 Hz.
Use this mixed-refresh pair as a stress test. Results on other hardware belong
in separate rows.

Before comparing results, identify the running executable, installed build
and candidate by digest. A running process can still be using a replaced
binary. Keep machine-specific records outside the repository.

| Observation | Why it matters |
| --- | --- |
| The 27 December motion test measured 149.22 wide and 149.90 closer SDL submissions/s during pans, around 30 source updates/s. It used virtual KWin, a 165 Hz override and dummy audio. | Keep these as historical observations. Physical pacing and battle performance still need a baseline. |
| That test logged three audio underruns switching to dual display and one in Settings. | Reproduce transitions using a physical audio device. |
| The running session logged drops to 1× model detail in wide views. The current [quality controller](../src/lb_pace.inc) holds a reduced ceiling until settings or dimensions change. | Record time at each detail level. Compare builds at identical quality before testing adaptive mode. |
| The [motion scheduler](../src/lb_refresh.inc) allows at most five steps per 30 Hz update. | The current ceiling during eligible motion is about 150 submissions/s. A 165 Hz display needs an average of 5.5 intervals per update. |

## P0 — Establish a safe, repeatable baseline

Work in order. Each checkbox can become an issue. Close it with a result,
the build identifier and a reproducible test.

- [ ] **LB-01 · Reproduce the playable build.** Inventory the local campaign,
  cutscene, audio, display and presence changes against the fork. Build from a
  clean checkout, record source revisions, dependencies and binary hashes, and
  launch with a private profile copy and separate settings. Prove save, reload,
  exit and rollback. Check that the real profile is unchanged in an isolated
  test with the normal game closed. Keep game data and personal files local.
- [ ] **LB-02 · Capture frame times.** Add an opt-in recorder around simulation,
  terrain, 3D models, sprite composition, uploads, each window's present and
  audio queue. Include late frames, dropped steps, fallback reasons, input
  latency and actual model scale. Buffer samples and write after the run.
  Compare recorder on/off and report overhead. Run the matrix below on the
  same build first to measure run-to-run variation.
- [ ] **LB-03 · Fix audio and layout transitions.** Trace device starvation,
  renderer recreation and blocking window calls. Exercise 20 layout swaps,
  10 cutscene transitions, Settings and repeated fast-forward releases.
  Require zero new underruns during the test, correct pitch, no stuck mute,
  correct pointer mapping and a usable single-screen fallback.
- [ ] **LB-04 · Lock down campaign visuals.** Compare to an unsmoothed reference.
  Click inside fog, navigate a small scripted map at both F8 settings, walk
  overlapping units past trees and check construction previews, health bars and
  HUD hit targets. Check straight lines and cuts on both movie screens. Require
  no transient reveals, stale tiles, displaced controls or invented movie detail.

- [ ] **LB-14 · Keep battle controls stable while zooming (LB-04).**
  Select a builder and keep the same command panel open. Sweep the wheel
  in both directions, ending at the original zoom. Repeat on a small map
  with F8 on and off. Check anchors, dimensions, button centers and inside
  and outside edges in both layouts. Also pan without zooming as a control.
  Keep the settings overlay, world markers and battle buttons separate.

  Compare `field_x` and `field_y` in the [timing capture](TIMING.md). A change
  in displayed size divided by guest size can resize the composited buttons
  even at constant HUD scale. Measure the final visual bounds and click
  targets together. Require stable control size within raster rounding,
  no false clicks beside them and unchanged world picking after zoom.

## P1 — Reduce the cost of a busy battle

- [ ] **LB-05 · Profile the worst frames.** Start with the slowest 1% in the
  wide battle. Rank CPU self-time, thread waits, GPU work, upload bytes and
  second-window stalls. Compare static and moving camera, then repeat with
  pathfinding and group movement toggled individually. Keep rules identical
  within each comparison. Choose the largest measured cost first.
- [ ] **LB-06 · Cut redundant rendering.** Test one change at a time, starting
  with reused terrain or HUD layers, smaller texture uploads, fewer copies or
  batched GPU draws as the trace warrants. Invalidate on fog, edits, scrolling
  and layout changes. Require equivalent pixels at source updates, a measured
  win outside run-to-run noise and no worse input or audio.
- [ ] **LB-07 · Recover detail under lighter load.** Compare fixed 1× and 2×
  with adaptive settings. Try restoring one step after sustained headroom.
  A brief spike should neither leave detail depressed indefinitely nor cause
  repeated quality changes during steady play.

**Proposed performance goal.** In a repeatable wide battle, reduce p99 frame
time by 30% or CPU time per simulated second by 25%, with no meaningful
regression in the other metric. Hold resolution, detail, rules and presentation
target constant. Publish both numbers and the baseline spread.

## P2 — High-refresh rendering

- [ ] **LB-08 · Separate display timing from simulation.** Prototype a read-only
  snapshot of camera, entities, visibility and HUD state. Redraw from scene
  data with pose smoothing disabled. Keep input events ordered, measure added
  latency and invalidate on cuts, teleport, fog changes and scene transitions.
  Compare simulation checkpoints against the same timed commands at 30 Hz.
- [ ] **LB-09 · Pace each display independently.** Start at 60 Hz, then test
  120 Hz on the internal panel and 165 Hz on the external display. Use elapsed
  time for fractional cadence. Ensure the 60 Hz companion window cannot throttle the main window.
  Compare against today's 150 mode. Keep a lower stable option for heavy maps.
- [ ] **LB-10 · Qualify a release candidate.** Run the [existing tests](README.md#verification),
  then a one-hour physical session including battles, menus, movies, display
  changes, fast-forward, saving and reloading. Check thermal slowdown, memory
  growth, audio gaps and progress counters. Require no crash, hang, save
  mismatch or sustained simulation slowdown. Verify the standard build still works.

**Proposed display gates.** During sustained motion at each supported target,
aim for at least 99% of scheduled frames delivered, p99 display interval within
1.5× the target interval and no unexplained stalls over 50 ms. Budgets are
16.67 ms at 60, 8.33 ms at 120 and 6.06 ms at 165. Report transitions separately.
If only SDL timestamps are available, mark physical pacing unverified.

## Benchmark recipe

Use AC power and a consistent power profile. Record the compositor, driver,
audio device, screen placement, thermal state and settings. Warm up for two
minutes. Run each timed case three times for 60 seconds from the same copied
checkpoint with the same camera route and orders. Alternate baseline and
candidate. Compare medians and keep the worst run. Log any divergence.

| Case | Exercise | Watch |
| --- | --- | --- |
| A | Static wide view, then a steady pan | Idle CPU, copies, frame spacing |
| B | Busy battle with overlapping units near fog and a bridge | Slowest frames, simulation rate, visibility |
| C | Repeat B with both screens, then swap primary view | Per-window waits, input lag, audio queue |
| D | Menu → movie → mission → fast-forward → menu | Transition stalls, audio continuity, pixel edges |

Record one row per run. Use `unknown` for unmeasured values.

| Build / case / run | Layout / Hz / scale | Updates/s | Redraws / presents per s | p50 / p95 / p99 ms | CPU s / sim s | GPU ms | Input p95 ms | Underruns / stalls | Evidence |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Pending | | | | | | | | | |

## Movement regression cases

- [ ] **LB-11 · Dead-end approach before a detour.** Capture during LB-05.
  A unit sometimes travels 75–100% down the blocked lane before turning
  around and taking the open lane. This is a player report awaiting a
  controlled reproduction. Keep any rule change opt-in and separate from
  rendering work.

```text
###########   # impassable terrain
#.......G.#   G destination beyond the partition
#....######   . passable ground
#....#....#
#....#....#
#....#....#
#....#....#
#....#....#
#....#....#
#....#....#
#....#....#
#.......S.#   S start aligned with the dead end
###########
```

1. Use static, fully visible terrain, no other blockers, and one small ground
   unit. Repeat with a mirrored layout, then open the right exit as a control.
   For each case compare normal and faster routing. Test AI and player orders
   separately. Add a group only after the single-unit case.
2. Record the order tick, first lane entered, maximum penetration, first
   route request, first route result, turnaround tick and total distance.
   Keep route-request delay separate from queue wait and search cost.
3. Test whether a known dead end can be avoided at the junction. Preserve
   direct movement through an open lane and verify that unseen dynamic
   obstacles cannot influence the route. Compare simulation cost in a crowd.

The [movement hierarchy](../../../docs/25-the-simulation.md) includes direct
segments, waiting, sidestepping and A* recovery. The [faster search rule](../src/lb_patches.cpp)
raises the shared planner budget. The trigger for the first search is a
separate question. Group destinations can add congestion to either case.

- [ ] **LB-12 · Formation targets beside walls and trees.** Compare a clear
  click, a click beside a wall and a narrow gap. Run the four combinations of
  Smarter Unit Movement and Faster Pathfinding. For each mover compare the
  proposed cell, the destination after stock correction and the final resting
  cell. Check unit footprints, region, known terrain and building occupancy.
  Track duplicate destinations and unnecessary detours.

  The [synthetic group test](../tests/test_group_orders.cpp) scores the
  actual hook's output against a separate obstacle mask. In a uniform region,
  three of seven targets intersected the three marked cells. Giving those
  cells another region ID excluded all three. The test ends before the stock
  game's destination correction. It cannot establish that a unit got stuck.

- [ ] **LB-13 · Queue behind a stalled leader.** Block the lead unit in a
  single-width passage, then repeat with a bypass. Time each follower's
  first movement, detour, resumption after clearing the obstruction and
  arrival. Distinguish unavoidable queuing, failure to use an open bypass
  and failure to resume. Check both AI and human orders. Keep path costs,
  visibility and game timing consistent across paired runs.

## Later

Revisit bridge congestion, formations, strategic AI, original challenge maps,
mission tools and separate bonus progression after the stability pass. Keep
gameplay changes independently switchable so performance work stays comparable.
