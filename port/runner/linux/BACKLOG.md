# LEGO Battles desktop backlog

The first milestone is a long, busy battle at 1440p with responsive controls,
stable audio and consistent frame times. Keep the simulation at **30 Hz** at
normal speed. Protect the campaign save and the original pixel art. New content
can wait until this works reliably.

## The list

Every piece of work has a row here and its commits end with
`Refs: LB-n`. Work that has no row gets one before it starts. A passing
remark of the owner is marked "idea".

States: **open**, **in work**, **committed** (hash), **installed** (version on
the laptop), **confirmed** (the owner has seen it in the game), **no** (reason).
A passing test never means confirmed.

| No. | What | Owner's words, date | State |
| --- | --- | --- | --- |
| LB-11 | Units walk into a dead end beside an open lane | "ai goes a bad path first before trying a new path" (30 Dec) | committed with "Units Find Their Way". On The Pond units of a group walk 0.97 times the straight way instead of 1.22, and 71 of 72 arrive instead of 33 of 36 (two runs after, one before) |
| LB-12 | Group targets in trees and walls | "in some cases is in trees and walls" (30 Dec) | committed with "Units Find Their Way". Where a tight place has no room for all, the earlier block of places still applies |
| LB-13 | One stuck unit blocks the line behind it | "they still do get stuck in a line if one guy gets stuck at all" (30 Dec) | open. A rule for it was tried on 30 Dec and taken out before the release: in some lanes units went to and fro for good. In the missions all 8 got past somebody in the way at 3 of 3 places, before 6, 8, 8 and 5 of 8 |
| LB-27 | A unit sometimes stops short of its target | "characters getting stuck" (30 Dec) | open. The original's planner gives a route up; about as often with the original movement as with the new one |
| LB-28 | Select and command more than nine units | "more than 9 selected cleanly implemented is the priority then", "3 is really the best since it handles the up scaling so much" (30 Dec) | committed: a box, two quick presses and an order take up to 64 units. Above nine the panel says how many and shows one portrait for each kind, with its number and one health bar. Offline only, with a switch. Played by script with real presses: 26 soldiers, and hero, builder and 14 soldiers in one box, all selected and all set off; 24 units of six kinds on the panel; switched off nine, as before |
| LB-29 | Portraits flash in the wrong team colour before a pause | none | open, small. Seen 30 Dec in pictures: while the panel fades to black, a red collar is blue for a moment. The recolouring does not recognise the faded picture; it was there before LB-28 |
| LB-15 | Slow and choppy with many units on screen | "it can get choppy and laggy with audio bugging out" (30 Dec), "its really choppy" (23 Dec) | in work. 362908b: with 50 fighters 28.7 instead of 26.8 steps a second, with 100 21.6 instead of 18.4. bff3653: a larger sound reserve, 161 gaps instead of 215 with 100 fighters in one recorded fight (three runs each). One flag for the stop question, three runs each: three players with about 60 units 28.1 instead of 26.1 steps a second, 23.5 instead of 21.6 right after the armies appear; two players walking 29.5 instead of 28.8. 4c2780a: shorter jumps between the game's functions, three runs each: 2 to 3 % less work per step, three players 24.6 instead of 23.6 steps a second when the armies appear and 28.4 instead of 27.9 in the first fight. Three players are still not at full speed |
| LB-16 | Slow cutscenes with broken sound | "like the cutscenes" (30 Dec) | translated film player, built into the laptop's stored translation (not in this repository). "King, Act 1": 60.1 instead of 53 pictures a second, no sound gaps, all 7 unlocked films equal in picture and sound. Counts as installed after a film was measured with the installed game |
| LB-09 | Moving pictures at the screen's 165 Hz | "was it not 165 fps before?" (28 Dec) | installed 7b00d57, committed d58a65f, was limited to 150. The menu's text names the real limit of 180 since 9d2ed2a |
| LB-14 | Zooming with the wheel changes the size of the controls | "scrolling changes the ui size" (30 Dec) | committed b638508: the controls keep their size when zooming out, clicks hit at the smallest and the largest zoom. Zoomed in close they still grow, to 2.5 times: open whether that should go too |
| LB-03 | Sound gaps when the display layout changes | none | in work. bff3653 keeps the sound fed while the display changes; to be counted in the running game |
| LB-17 | Clicking into fog shows parts of it for a moment | "clicking in the fog of war reveals parts of it for a moment" (27 Dec) | called fixed before the move (27 to 29 Dec), to be checked again |
| LB-18 | Controls appear at their old DS position in the middle | "so weirdly in the middle" (27 Dec) | only in one small window: panels that were moved by hand keep their distance from the edge in pixels, so they land in the middle. Put aside, the owner plays on two screens ("i dont really ever use this feature", 30 Dec) |
| LB-19 | Small story maps limit the view | "some levels confine the map size and that sucks" (27 Dec) | F8 exists since before the move, edges to be checked |
| LB-20 | Check mark half missing while building | screenshot (27 Dec) | called fixed before the move, to be checked at several zooms |
| LB-21 | Health bars come off moving units | none | installed 7b00d57, committed 2a2a707 |
| LB-22 | Fine wheels zoom unevenly or not at all | none | installed 7b00d57, committed f9a8a05 |
| LB-23 | A failed change out of fullscreen leaves a broken window | none | installed 7b00d57, committed dcec789 |
| LB-06 | Pictures are drawn that nobody sees | "what is all my cpu being used on" (23 Dec) | second screen installed cf8cf19, battle picture 362908b (3fbe216 had no effect in the game) |
| LB-05 | Find what the slowest moments cost | "huge performance increase" (30 Dec) | in work, first figures 30 Dec |
| LB-02 | Counters for late steps, late pictures and sound gaps | none | committed 99dee45, earlier parts installed cf8cf19 |
| LB-07 | Bring back model detail after a slow moment | none | open |
| LB-08 | Draw from the scene instead of from finished pictures | none | in work. Units in groups, behind buildings and at the edge of the fog now glide: of 29.8 steps a second 29.0 get in-between pictures while walking (17.6 before) and 24.1 in a fight (6.9 before), one recorded battle. Costs 0.5 to 0.9 ms a step. Still refused: units behind dust and hit stars. Next: the game on a thread of its own |
| LB-01 | Rebuild the installed game from the sources | none | installed 7b00d57 by the updater, way back exists |
| LB-10 | Release check of one hour | "100% the game" (27 Dec) | open |
| LB-24 | One source: laptop fork, snapshot and private patch together | none | the laptop's own patch is committed as three commits, code unchanged. Open: the public fork |
| LB-26 | One list, clean commits, releases with a name | "a solid routine and workflow [...] so its own work is easily trackable and it makes professional commits" (30 Dec) | in work |
| LB-25 | New maps, missions and other content | "could we add content? levels? maps?" (30 Dec) | idea, after stability |

A fix for speed counts only when a counter in the running game shows that it does
its work. A faster test program alone is not enough.

The sections below hold the details of single rows.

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
