"""Check that High refresh motion menu, search, and README texts match the real limit."""

import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.dont_write_bytecode = True

RUNNER = Path(__file__).resolve().parents[1]
SRC = RUNNER / "src"
DOCS = RUNNER / "linux"

PROBE = r"""
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
struct SDL_Renderer {};
struct SDL_Texture {};
struct SDL_Rect { int x, y, w, h; };
int SDL_RenderCopy(SDL_Renderer*, SDL_Texture*, SDL_Rect*, SDL_Rect*) { return 0; }
uint8_t qol_ui[1024][2048];
#include "lb_motion.inc"
uint8_t mv_kind[1024][2048];
uint32_t mv_under[1024][2048];
extern "C" int mv_enabled() { return 1; }
extern "C" int mv_fast() { return 1; }
extern "C" int mv_poses() { return 1; }
extern "C" int motion_units(int*, int) { return 0; }

int main() {
    int best = 0;
    for (int hz = 60; hz <= 480; ++hz) {
        DisplayCadence c;
        c.screen(hz);
        int total = 0;
        for (int pair = 0; pair < 30; ++pair) {
            for (int pos = c.first(); pos <= c.steps; pos += c.gap)
                ++total;
        }
        if (total > best)
            best = total;
    }
    std::printf("%d\n", best);
    return 0;
}
"""


def measure_cadence_limit() -> int:
    cxx = os.environ.get("CXX", "clang++")
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text(PROBE, encoding="utf-8")
        subprocess.run(
            [cxx, "-std=c++20", "-O1", f"-I{SRC}", str(src), "-o", str(exe)],
            check=True,
        )
        out = subprocess.check_output([str(exe)], text=True).strip()
    return int(out)


def join_c_literals(expr: str) -> str:
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', expr)
    raw = "".join(parts)
    text = raw.replace("\\n", " ").replace("\\t", " ").replace('\\"', '"').replace("\\\\", "\\")
    return " ".join(text.split())


def overlay_help_text(label: str) -> str:
    text = (SRC / "lb_overlay.cpp").read_text(encoding="utf-8")
    pattern = re.compile(
        r'ImGui::Checkbox\(\s*"' + re.escape(label) + r'"\s*,[^;]+;\s*'
        r'help\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)\s*;',
        re.S,
    )
    match = pattern.search(text)
    if not match:
        raise AssertionError(f"Could not find Checkbox + help() for {label!r} in lb_overlay.cpp")
    return join_c_literals(match.group(1))


def menu_index_help_text(label: str) -> str:
    text = (SRC / "lb_menu_index.inc").read_text(encoding="utf-8")
    pattern = re.compile(
        r'\{"Settings",\s*"Display",\s*"' + re.escape(label) + r'",\s*"((?:[^"\\]|\\.)*)"\},'
    )
    match = pattern.search(text)
    if not match:
        raise AssertionError(f"Could not find {label!r} entry in lb_menu_index.inc")
    return join_c_literals('"' + match.group(1) + '"')


def readme_note_text(label: str) -> str:
    text = (DOCS / "README.md").read_text(encoding="utf-8")
    pattern = re.compile(
        r"^- \*\*" + re.escape(label) + r"\*\*(.*?)(?=\n- |\n\n|\Z)",
        re.M | re.S,
    )
    match = pattern.search(text)
    if not match:
        raise AssertionError(f"Could not find {label!r} bullet in README.md")
    return " ".join(match.group(1).split())


class HighRefreshLimitTextTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.limit = measure_cadence_limit()

    def test_overlay_matches_cadence_limit(self):
        overlay = overlay_help_text("High refresh motion")
        match = re.search(r"up to (\d+) FPS", overlay)
        self.assertIsNotNone(match, f"No 'up to N FPS' in overlay text: {overlay!r}")
        self.assertEqual(
            int(match.group(1)),
            self.limit,
            f"Overlay text says {match.group(1)} FPS, DisplayCadence allows up to {self.limit}",
        )

    def test_search_matches_overlay_and_cadence_limit(self):
        overlay = overlay_help_text("High refresh motion")
        search = menu_index_help_text("High refresh motion")
        self.assertEqual(
            overlay,
            search,
            "Menu help text in lb_overlay.cpp and search text in lb_menu_index.inc differ",
        )
        match = re.search(r"up to (\d+) FPS", search)
        self.assertIsNotNone(match, f"No 'up to N FPS' in search text: {search!r}")
        self.assertEqual(
            int(match.group(1)),
            self.limit,
            f"Search text says {match.group(1)} FPS, DisplayCadence allows up to {self.limit}",
        )

    def test_search_knows_every_option(self):
        pages = (SRC / "lb_overlay.cpp").read_text(encoding="utf-8")
        index = (SRC / "lb_menu_index.inc").read_text(encoding="utf-8")
        labels = re.findall(r'ImGui::Checkbox\("([^"#]+)"', pages)
        self.assertGreater(len(labels), 50)
        self.assertEqual([], [one for one in labels if f'"{one}"' not in index])

    def test_readme_matches_cadence_limit(self):
        readme = readme_note_text("High refresh motion")
        match = re.search(r"up to (?:[\d, ]+or )?(\d+) presentations per second", readme)
        self.assertIsNotNone(match, f"No presentation limit in README bullet: {readme!r}")
        self.assertEqual(
            int(match.group(1)),
            self.limit,
            f"README says up to {match.group(1)}, DisplayCadence allows up to {self.limit}",
        )


if __name__ == "__main__":
    unittest.main()
