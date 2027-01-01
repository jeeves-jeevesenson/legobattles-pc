# LEGO Battles for Linux

A Linux desktop version of **LEGO Battles** (Nintendo DS, 2009). It is a fork of
[AgitationSkeleton's PC port](https://github.com/AgitationSkeleton/legobattles-pc),
which translates the game's own ARM code to C and runs it as a native program.
The port itself is AgitationSkeleton's work, and this fork is based on its release
0.4.32. What it adds is a build for Linux desktops with one or two monitors, high
refresh rates, better pathfinding and faster big battles.

**Everything this fork adds was written by AI**, the code as well as the text,
this page included: by Claude, OpenAI's Codex and Google's Antigravity. None of
it was written by hand. I decide what gets built and test it by playing.

On Windows, use the [original](https://github.com/AgitationSkeleton/legobattles-pc).
It has ready-made downloads. The additions below have not been tested on Windows.

**You need your own copy of the game.** This repository contains no ROM, no BIOS
and no game assets. The build takes a dump of the European cartridge.

## What this fork adds

**Display**

- Fullscreen on one or two monitors, with the DS top screen on the second one.
- Smoother scrolling and walking on fast monitors, with up to 180 frames per
  second. The battle itself still runs at 30 steps per second.
- The buttons keep their size when you zoom out.
- A campaign panel (F7) shows what you have collected.

**Units**

- Select up to 64 units at once instead of nine. Above nine, the panel shows one
  portrait for each kind, up to nine kinds.
- Units look for an open route before they set off, so they walk into fewer dead
  ends.
- A group sent to a spot beside trees, walls or water spreads to free places
  near it, if there is room.

**Speed and sound**

- Big battles need less processor time, and their sound breaks up less often.
  Very big ones still slow down.
- Sound keeps its normal pitch while you fast-forward.

The changes to units are for games against the computer and stay off online. Two
switches in the menu (F1) under Balance > Spells turn them off: "Select More Than
Nine Units" and "Units Find Their Way".
[What's new](port/runner/linux/WHATSNEW.md) has the details.

## Build and play

There is no ready-made download of this fork. One script builds the game from
your cartridge dump and downloads the other sources it needs.

1. Install the packages.

   Arch Linux:

   ```sh
   sudo pacman -S --needed base-devel clang cmake git curl unzip python pkgconf sdl2-compat soundtouch zlib
   ```

   Debian 12 and Ubuntu 24.04:

   ```sh
   sudo apt install build-essential clang cmake git curl unzip python3 pkg-config libsdl2-dev libsoundtouch-dev zlib1g-dev
   ```

2. Get the source.

   ```sh
   git clone https://github.com/jeeves-jeevesenson/legobattles-pc
   cd legobattles-pc
   ```

3. Build and start it. Keep the dump outside this folder and give its full path.
   The first build goes online for the other sources. The translated game code is
   large, so start with two jobs if you are short of memory.

   ```sh
   export LB_ROM="/path/to/your/European cartridge.nds"
   ./port/build-linux.sh --desktop --check
   ./port/build-linux.sh --desktop --jobs 2
   ln -s -- "$LB_ROM" "build/rom/LEGO Battles.nds"
   ./build/play.sh
   ```

   `--check` looks for the packages and the right dump, SHA-1
   `da60469bd143eb8f47ecf0d7951181b4783c91b4`. Later, `./build/play.sh` is enough.

Your save is `build/saves/LEGO Battles.sav`. Back it up before you build a newer
version. A save from a cartridge or an emulator can be imported in the menu (F1)
under Settings > Saves. That replaces every profile in the current save. Type the
file's full path there, the Browse button does nothing on Linux yet.

It is played and tested on Arch Linux with an NVIDIA card. Other distributions,
other graphics cards and online games have had little or no testing. The
[Linux guide](port/runner/linux/README.md) covers the build options, the tests
and how the changes are applied to the original source.

## Controls

The mouse takes the place of the stylus. The keys for the DS buttons can be changed
in the settings.

| Key | Action |
| --- | --- |
| F1 or Esc | Menu, with the settings |
| W/A/S/D or arrows, wheel | Move the camera, zoom |
| Space or right click | Deselect |
| Hold Tab | Fast-forward |
| F7 | Campaign panel |
| F8 | Fit a small map to the screen or fill it |
| F9 | Frames per second and drawing statistics |
| F10, Shift+F10 | One or two monitors, swap them |
| F11 or Alt+Enter | Fullscreen |
| Z/X/C/V, Q/E, Enter, Backspace | A/B/X/Y, L/R, Start, Select |

Online play, mod maps, balance presets and lobby servers come from the original
and are described in [its README](https://github.com/AgitationSkeleton/legobattles-pc#readme).

## What is where

| Path | Contents |
| --- | --- |
| [`port/runner/linux/`](port/runner/linux/) | This fork's build, guide, list of open work and release notes |
| [`port/runner/src/`](port/runner/src/) | C++ sources, the original's and this fork's. The build adds them to the source of release 0.4.32 |
| [`port/`](port/) | The recompiler's configuration and patches, and the build scripts |
| [`docs/`](docs/) | The original project's research: formats, simulation, renderer, multiplayer |
| [`src/`](src/), [`config/`](config/), [`tools/`](tools/) | Rewritten game functions, symbol tables, Python tools |
| [`services/`](services/) | The lobby server |

## Credits

- **AgitationSkeleton** made the PC port and the research in `docs/`.
- **GemmaTarnished** contributed the first Linux build.
- **Jaime A. Vives** ([jamsteh](https://github.com/jamsteh)) made Visuals 2.0, the
  cutscene theatre and the cutscene upscaling, which uses Anime4K by bloc97.
- **[ndsrecomp](https://github.com/mstan/ndsrecomp)** by Matthew Stanley and
  contributors is the recompiler and runner underneath, and
  **[melonDS](https://melonds.kuribo64.net/)** supplies the 3D engine, the
  rasterisers and the Wi-Fi model.

## Licence

The port's own code and documentation, this fork's included, are under the **GNU
General Public License v3.0 or later** ([`LICENSE`](LICENSE)). The finished
program is too, because it includes melonDS code. ndsrecomp as a whole is under
the PolyForm Noncommercial License 1.0.0, so this fork is noncommercial too.
Parts by others keep their own licences, listed in
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

LEGO Battles is © Warner Bros. Interactive Entertainment and the LEGO Group. This
is an unofficial fan project, not affiliated with or endorsed by them.
