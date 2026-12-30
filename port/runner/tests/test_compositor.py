"""Compare the generated Linux mixer to the release mixer. No ROM or display needed."""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "linux"))
import compositor
import terrain


def exercise(tree: Path, tmp: Path) -> None:
    src = tmp / "runner/src"
    src.mkdir(parents=True)
    gpu = src / "gpu2d.cpp"
    wide = src / "lb_wide2d.inc"
    for path in (gpu, wide):
        shutil.copyfile(tree / "runner/src" / path.name, path)
    original = wide.read_text(encoding="utf-8")

    for stage, path in ((terrain.apply_map, gpu), (compositor.apply, wide)):
        before = gpu.read_bytes(), wide.read_bytes()
        with path.open("ab") as f:
            f.write(b"// changed upstream\n")
        changed = gpu.read_bytes(), wide.read_bytes()
        try:
            stage(tmp)
        except ValueError:
            if changed != (gpu.read_bytes(), wide.read_bytes()):
                raise AssertionError("A rejected stage wrote partial changes")
        else:
            raise AssertionError("A changed upstream source was accepted")
        gpu.write_bytes(before[0])
        wide.write_bytes(before[1])
        stage(tmp)

    # Compile the actual generated code and the original scalar mixer together
    # with only the relevant register definitions and colour helpers.
    renderer = gpu.read_text(encoding="utf-8")
    patched = wide.read_text(encoding="utf-8")
    end = "// LB_FASTROW=check: the fast row goes here"
    reference = original[original.index("void lb_fast_row("):original.index(end)]
    cpp = (
        PREAMBLE
        + renderer[renderer.index("uint32_t rgb6("):renderer.index("struct TextLine {")]
        + renderer[renderer.index("struct BgLine {"):renderer.index("enum class BgKind")]
        + patched[patched.index("struct LbFastLayer"):patched.index(end)]
        + reference.replace("void lb_fast_row(", "void reference(")
        + MAIN
    )
    source = tmp / "test.cpp"
    exe = tmp / "test"
    source.write_text(cpp, encoding="utf-8")
    compiler = shlex.split(os.environ.get("CXX", "c++"))
    subprocess.run(compiler + ["-std=c++17", "-O2", str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


PREAMBLE = """
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <random>
constexpr int kMaxAdaptiveWidth = 2048;
struct Unit { uint32_t bldcnt, eva, evb, evy; };
struct Pixel { uint32_t color; uint8_t target, order; };
uint8_t mv_kind[1][2048];
uint32_t mv_under[1][2048];
"""

MAIN = r"""
int main() {
    std::mt19937 rng(111);
    const int widths[] = {257, 736, 1364, 2048};
    BgLine rows[3]{};
    rows[0].prio = 1; rows[0].order = 3; rows[0].target = 4;  // fog
    rows[1].prio = 3; rows[1].order = 2; rows[1].target = 2;  // terrain
    rows[2].prio = 0; rows[2].order = 4; rows[2].target = 8;  // BG3
    uint32_t sprites[2048], none[2048]{}, actual[2048], expected[2048], ground[2048];
    uint8_t cover[2048], top[2048], below[2048];
    int count = 0, moving = 0;
    for (int j = 0; j < 2048; ++j) {
        const int w = widths[j % 4], extra = (w - 256) / 2;
        rows[0].decoded_width = rows[1].decoded_width = w;
        rows[2].decoded_width = j % 13 ? 256 : w;
        rows[2].color.fill(0);
        const int n = j % 3 ? 3 : 2;
        const bool strip = j % 5 == 0;
        if (strip) rows[2].color[rng() % 256] = 0x8012;
        Unit u{unsigned(rng() & 0x3fff), unsigned(rng() % 17),
               unsigned(rng() % 17), unsigned(rng() % 17)};
        const Pixel base{rgb6(rng()), 32, 5};
        const unsigned mode = j % 7 ? 0 : 1 + rng() % 2, mb = rng() % 17;
        const uint8_t* mask = j % 11 ? cover : nullptr;
        for (int x = 0; x < w; ++x) {
            rows[0].color[x] = rng();
            rows[1].color[x] = rng();
            sprites[x] = x % 3 ? rng() : 0;
            if (x % 5 == 0) sprites[x] |= 0x1f000000;
            cover[x] = rng() % 10 == 0;
        }
        reference(u, w, extra, true, 0, 256, rows, n, sprites, 2, mask,
                  base, mode, mb, top, expected);
        // A second pass without sprites exposes the colour to restore when
        // motion moves a sprite, including any terrain/backdrop alpha blend.
        reference(u, w, extra, true, 0, 256, rows, n, none, 2, mask,
                  base, mode, mb, below, ground);
        lb_fast_row(u, w, extra, true, 0, 256, rows, n, sprites, 2, mask,
                    base, mode, mb, nullptr, actual, nullptr, 0, 0, 0);
        const unsigned effect = (u.bldcnt >> 6) & 3;
        const bool simple = n == 2 || (!strip && rows[2].decoded_width == 256);
        const bool recoverable = simple || !(effect == 1 && (u.bldcnt & 2));
        for (int x = 0; x < w; ++x) {
            const bool movable = top[x] == 2 && below[x] == 3 && !(mask && mask[x])
                && ((sprites[x] >> 24) & 31) == 31 && !mode && effect <= 1 && recoverable;
            const int base_kind = movable ? 132 : top[x] == 6 ? 32 : 1 << (top[x] - 2);
            const int kind = base_kind == 4 && effect == 1 && (u.bldcnt & 4) ? 68 : base_kind;
            if (actual[x] != expected[x] || mv_kind[0][x] != kind
                || (movable && mv_under[0][x] != ground[x])) {
                std::fprintf(stderr, "Mismatch on row %d, x=%d, width=%d\n", j, x, w);
                return 1;
            }
            moving += movable;
        }
        count += w;
    }
    std::printf("%d matching pixels, including %d movable sprite pixels\n", count, moving);
    return moving == 0;
}
"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tree", type=Path, nargs="+", help="Extracted pre-hooked runner source")
    for tree in parser.parse_args().tree:
        print(f"Checking {tree}", flush=True)
        with tempfile.TemporaryDirectory() as tmp:
            exercise(tree, Path(tmp))
