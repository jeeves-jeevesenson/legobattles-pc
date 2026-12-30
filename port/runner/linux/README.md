# Linux desktop build

The optional desktop build adds dual fullscreen, a campaign collection
panel, pitch-preserving fast-forward and motion smoothing to the Linux port.
It targets the **v0.4.32 release runner**. The standard build and the Windows
release workflow do not enable these hooks.

See the [desktop backlog](BACKLOG.md) for proposed stability work,
performance targets and the benchmark procedure.

## Build and play

Use your own supported European cartridge dump. Keep it outside your
checkout. Commands below assume you are in the repository root.

Install the development packages for your distribution. The generated
code is large, so start with two build jobs on a memory-constrained system.

**Arch Linux**

```sh
sudo pacman -S --needed base-devel clang cmake git curl unzip python pkgconf sdl2-compat soundtouch zlib
```

**Debian 12 and Ubuntu 24.04**

```sh
sudo apt install build-essential clang cmake git curl unzip python3 pkg-config libsdl2-dev libsoundtouch-dev zlib1g-dev
```

```sh
export LB_ROM="/path/to/your/European cartridge.nds"
./port/build-linux.sh --desktop --check
./port/build-linux.sh --desktop --jobs 2
ln -s -- "$LB_ROM" "build/rom/LEGO Battles.nds"
./build/play.sh
```

The link is a one-time step for an empty `build/rom/` folder. The game
reads the cartridge there at runtime. Keep `build/saves/` backed up,
especially before changing versions. Use a separate checkout for testing
when you have an existing installation.

Leave `NDSRECOMP`, `LB_RUNNER_TREE` and `LB_VERSION` unset for automatic
setup. The script checks the release source archive, then works on a
private copy under `port/runner/tree/`. Developers can supply a matching
unmodified pre-hooked source tree through the [Linux build overrides](../../build-linux.sh).
The default launch leaves the interactive diagnostics listener off.
Set `LB_LOCAL_DIAGNOSTIC=1` only when using the local development tools.

## Split builds for repeat testing

After a complete local v0.4.32 desktop build, you can move runner compilation
to a trusted x86-64-v2 Linux machine. Use a compatible C++ ABI and library
versions on both hosts. Install Ninja and optionally ccache on the builder.
Keep the cartridge, generated code, bank library, registry object, saves and
installation on the original machine. Rebuild those local objects if the
release, toolchain, bank generator or bank inputs change.

Export just the desktop source from a committed revision. Pass the full
revision ID to the builder alongside the tar file.

```sh
rev=$(git rev-parse HEAD)
git archive "$rev" port/runner/{linux,src,tests} port/build-linux.sh LICENSE > desktop.tar
```

In a fresh directory on the builder, use the same pinned unpacked release
and ImGui sources as the local build. Set `rev` to the exported commit ID.

```sh
tar xf desktop.tar
port/runner/tests/linux.sh "$release" "$imgui"
python3 port/runner/linux/build_archive.py "$release" "$imgui" out "$rev" --jobs 2
```

Return only `out/artifacts` over an authenticated connection. From the
original checkout, verify the expected revision and link to a new directory.
The linker checks the complete manifest before creating any output.
Checksums detect transfer errors. Only link trusted builds.

```sh
test "$(cat "$artifacts/REVISION")" = "$rev" &&
  port/runner/linux/link_archive.sh "$artifacts" port/runner/build "$candidate"
```

Use the candidate as the input to the [isolated run procedure](#isolated-campaign-runs).
The split build never installs the executable.

## Controls

Use **Enhanced** view for the desktop layouts. Open **F1 → Settings → Display**
to change the rendering options. In-game bindings and text input take
precedence over desktop shortcuts.

| Shortcut | Action |
| --- | --- |
| F7 | Show campaign progress and distinguish in-mission minikits from saved progress. Play continues. |
| F8 | Fit a small mission or fill the screen. Fitting can show empty borders. |
| F9 | Show presentation rate, resolution, model scale and interpolation statistics. |
| F10 | Switch between one and two fullscreen displays. |
| Shift+F10 | Swap the main view and the top screen. |
| F11 or Alt+Enter | Toggle desktop fullscreen. |
| Hold Tab | Fast-forward with tempo-adjusted audio. Automatic intro skipping stays silent. |

The game remembers the layout in `display.cfg`. Use `LB_LAYOUT=dual ./build/play.sh`
for a session override. Other values are `window` and `full`. Dual mode requires
two non-overlapping SDL displays. The top screen uses a second renderer.
If the second display is unavailable, the game falls back to a single display.

## What the FPS counter measures

Leave **Steady game pacing** on for the 30 Hz battle simulation. With
**Smooth camera scrolling** enabled, check the following options.

- **Smooth unit movement** repositions visible units and their health bars
  between game updates, also in groups, behind buildings and models, below
  buttons and at the edge of the fog. A unit behind a half transparent
  effect, or one whose picture is uncertain, keeps the place the game drew
  it in while the others move on.
- **Smooth sprite animation** adds an intermediate pose when consecutive
  outlines or color runs match. Turn this off to keep the original poses
  while still smoothing movement.
- **High refresh motion** uses the active display rate to budget up to
  180 presentations per second during motion. Disable it for
  a 60 FPS target. Static scenes need fewer presentations.
- **Adaptive 3D resolution** lowers the requested model scale under load.
  The model setting does not increase the source resolution of sprites.

F9 counts SDL presentations on the main window. Physical display refresh,
simulation updates and unique animation poses can all have different rates.
Menus, fast-forward and active high-resolution model frames use the regular
presentation path. If audio falls behind, extra presentations pause briefly.

## Isolated campaign runs

Use an **offline backup** of a European profile. The runner saves settings
beside its executable. A symlink to a live runner can therefore change the
original settings even when the working directory is different.

From the repository root, prepare a new directory outside the checkout.

```sh
run=$(mktemp -d)/desktop
python3 port/runner/linux/stage_run.py build "$run" --snapshot "$LB_BACKUP"
```

Staging copies only the executable, game configuration and 512-byte profile.
It never launches the game. Settings start fresh. The output directory must
not exist. Its private `run.json` records the staged executable and config
digests plus the base version when available. Pass `--running-pid PID` to
compare against an already-running process. Record the source revision at
build time separately. Reusing an old build directory can hide a stale binary.

With the regular game closed, verify the live profile digest before and after
the test. Use an absolute path to your cartridge in `LB_ROM` and keep network
features off. Each comparison should start in a newly staged directory.

```sh
(
  cd "$run" || exit 1
  LB_DISCORD=0 ./LegoBattles dummy 4000000000 --rom "$LB_ROM" \
    --config game.toml --boot direct --save-path "saves/LEGO Battles.sav" \
    --interactive --generated-firmware --network off --freebios --rtc-host
)
```

Check a saved change after reopening the same test directory. To roll back,
stage the original backup again. Never restore a test profile over a live save.
The staged directory isolates files for trusted builds. It is not a sandbox.

For per-frame measurements, see the [optional timing recorder](TIMING.md).

## Verification

The [Linux desktop workflow](../../../.github/workflows/linux-desktop.yml)
uses public source and synthetic inputs only. It checks the compositor
against the release renderer, tests motion and pitch, and syntax-checks
the modified runner translation units. It does not link the game or test
a physical display. To run the same checks after automatic setup, use

```sh
port/runner/tests/linux.sh \
  .linux-build-deps/runner-source-0.4.32/LegoBattles-PC-0.4.32-runner-source \
  .linux-build-deps/imgui
```

For a local gameplay check, use a copy of a profile and try these steps.

1. Start a campaign mission, open F7, and confirm the profile counts.
2. Select a unit and walk across clear ground, behind another unit and
   toward fog. Check the health bar, selection marks and visible terrain.
3. Pan with F9 on. Toggle the smoothing options individually. Check that
   the camera stops cleanly and the game clock keeps its normal speed.
4. Toggle F8 and zoom. Check the map edges and click targets on both layouts.
5. Toggle F10, swap displays and return to windowed mode. Hold and release
   Tab. Listen for audio gaps, including around cutscene transitions.
6. Quit and reopen the game. Confirm the saved profile and layout.

The full build has been exercised on Arch Linux with SDL2 compatibility
libraries, NVIDIA graphics and virtual KWin displays. There were brief audio
buffer underruns during cutscene and display changes in a dummy-device test.
Physical audio, other graphics drivers and online multiplayer still need
independent testing.

## Maintaining the hooks

The downloaded release already contains upstream hooks. The desktop
[assembler](assemble.py) copies an explicit list of maintained sources and
applies ordered edits to that build copy. Source guards isolate the shared
files from other builds. Hooks reject unexpected source fingerprints or
ambiguous anchors. For a release update, review each upstream change before
updating any fingerprint, then rerun the source checks and campaign test.

Keep ROMs, firmware, generated banks, captures, saves, settings and compiled
runners out of contributions. Report the release, distribution, SDL backend,
GPU, refresh rate and steps to reproduce a problem.
