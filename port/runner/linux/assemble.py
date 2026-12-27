"""Install opt-in desktop hooks in the Linux build's private copy of v0.4.32.

The public release already contains the Windows hooks and a frozen copy of
the port sources. Overlay only files owned by this series. Keep the source
archive, dependency checkouts and the standard build untouched.
"""

import argparse
import shutil
from pathlib import Path

import decode
import display
import audio
import view
import coverage
import terrain
import runtime

PORT = Path(__file__).resolve().parents[1]
SOURCES = (
    "lb_overlay.cpp",
    "lb_display.inc",
    "lb_collection.inc",
    "lb_turbo.inc",
    "lb_widemap.cpp",
    "lb_patches.cpp",
    "lb_hud.cpp",
    "lb_hires_front.inc",
    "lb_hires_soft.inc",
    "lb_pace.inc",
    "lb_visuals.cpp",
)


def assemble(tree: Path) -> None:
    runner = tree / "runner"
    cmake = runner / "CMakeLists.txt"
    original = cmake.read_text(encoding="utf-8")
    if "LB_LINUX_DESKTOP" in original or "add_executable(nds_runner" not in original:
        raise ValueError("Expected a fresh assembled runner tree")
    for name in SOURCES:
        subdir = "vendor/melonds" if name == "lb_hires_soft.inc" else "src"
        shutil.copyfile(PORT / "src" / name, runner / subdir / name)

    decode.apply(tree)
    display.apply(tree)
    audio.apply(tree)
    view.apply(tree)
    coverage.apply(tree)
    terrain.apply_map(tree)
    runtime.apply(tree)

    with cmake.open("a", encoding="utf-8") as config:
        config.write("""
# Linux desktop extensions are isolated to the runner target.
target_compile_definitions(nds_runner PRIVATE LB_LINUX_DESKTOP=1)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SOUNDTOUCH REQUIRED IMPORTED_TARGET soundtouch)
target_link_libraries(nds_runner PRIVATE PkgConfig::SOUNDTOUCH)
""")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tree", type=Path, help="disposable copy of the release tree")
    try:
        assemble(parser.parse_args().tree)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
