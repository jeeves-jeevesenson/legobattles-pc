"""Install opt-in desktop hooks in the Linux build's private copy of v0.4.32.

The public release already contains the Windows hooks and a frozen copy of
the port sources. Overlay only files owned by this series. Keep the source
archive, dependency checkouts and the standard build untouched.
"""

import argparse
import shutil
from pathlib import Path

import audio
import compositor
import coverage
import decode
import dispatch
import display
import presentation
import runtime
import stopflag
import terrain
import timing
import view

PORT = Path(__file__).resolve().parents[1]
SOURCES = (
    "lb_collection.inc",
    "lb_discord.cpp",
    "lb_menu_index.inc",
    "lb_visuals_front.inc",
    "cinema.inc",
    "lb_display.inc",
    "lb_frame_trace.h",
    "lb_hires_front.inc",
    "lb_hud_anchor.h",
    "lb_demo.cpp",
    "lb_hires_soft.inc",
    "lb_hud.cpp",
    "lb_motion.inc",
    "lb_overlay.cpp",
    "lb_overlay.h",
    "lb_pace.inc",
    "lb_patches.cpp",
    "lb_phase.inc",
    "lb_refresh.inc",
    "lb_routes.inc",
    "lb_scene.h",
    "lb_scene.inc",
    "lb_scroll.inc",
    "lb_matchpic.cpp",
    "lb_select.inc",
    "lb_select_kinds.inc",
    "lb_panel_count.inc",
    "lb_held.inc",
    "lb_smooth.inc",
    "lb_steps.inc",
    "lb_tracker.inc",
    "lb_turbo.inc",
    "lb_visuals.cpp",
    "lb_widemap.cpp",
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
    compositor.apply(tree)
    presentation.apply(tree)
    runtime.apply(tree)
    timing.apply(tree)
    stopflag.apply(tree)
    dispatch.apply(tree)

    from anchors import Source
    front = Source(runner / "src/frontend.cpp")
    front.replace("void destroy_presentation(FrontendPresentation& presentation) {",
                  "static void close_theatre();\nvoid destroy_presentation(FrontendPresentation& presentation) {\n    close_theatre();")
    front.replace("    lb_overlay_set_top_pixels(top_pixels, top_width, kScreenHeight);  /* legobattles-decomp */",
                  "    if (!lb_visuals_theatre_active() || !lb_setting_movie_pixels()) cinema::player.reset();\n"
                  "    lb_overlay_set_top_pixels(top_pixels, top_width, kScreenHeight);  /* legobattles-decomp */\n"
                  "    if (presentation.gl_top || presentation.separate || !lb_setting_enhanced())\n"
                  "        top_pixels = lb_top_titled(top_pixels, top_width, kScreenHeight);")
    front.replace("lb_theatre_draw(presentation, lb_film);",
                  "lb_theatre_draw(presentation, lb_film, top_pixels, top_width);")
    front.write()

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
