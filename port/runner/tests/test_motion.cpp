#include <vector>
#include <random>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cassert>
#include <cstring>
#include <numeric>
struct SDL_Renderer {};
struct SDL_Texture {};
struct SDL_Rect {
    int x, y, w, h;
};
SDL_Rect in, at;
int SDL_RenderCopy(SDL_Renderer*, SDL_Texture*, SDL_Rect* f, SDL_Rect* t) {
    in = *f;
    at = *t;
    return 0;
}
uint8_t qol_ui[1024][2048];
#include "lb_motion.inc"
uint8_t mv_kind[1024][2048];
uint32_t mv_under[1024][2048];
int X = 50, Y = 46, N = 1, Gen = 0, enabled = 1;
extern "C" int mv_enabled() { return enabled; }
extern "C" int mv_fast() { return 1; }
extern "C" int mv_poses() { return 1; }
extern "C" int motion_units(int* r, int cap) {
    assert(cap >= N);
    for (int i = 0; i < N; ++i) {
        r[0] = Gen * 256 + i;
        r[3] = X + 8 * i;
        r[4] = Y;
        r[5] = r[3] + 24;
        r[6] = Y + 24;
        r += 7;
    }
    return N;
}
static constexpr int w = 304, h = 195, pad = 16, pitch = w + 2 * pad;
std::vector<uint32_t> src(w* h), atlas(pitch * (2 * h + 2 * pad));
void paint(int pos, int pose = 0) {
    X = pos;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            unsigned g = 0xff000000u + x + y * w;
            int l = 5 + ((y - Y) > 11 ? pose : 0);
            bool object = (y >= Y && y < Y + 24 && x - X >= l && x - X < l + 12) ||
                          (y >= Y - 10 && y < Y - 2 && x >= X && x < X + 22);
            mv_kind[y][x] = object ? 132 : 2;
            mv_under[y][x] = g;
            src[y * w + x] = atlas[(y + pad) * pitch + x + pad] = object ? 0xff777777u : g;
        }
}
void check(bool expected, bool cont = true) {
    motion.collect(src.data(), w, h, 0, 0, cont);
    assert(motion.items.size() == (unsigned)expected);
    if (!expected)
        return;
    int used = h + 2 * pad;
    assert(motion.pack(atlas.data(), pitch, pad, h, used, src.data(), w));
    for (int k = 2; k <= 5; ++k)
        for (int pos = 1; pos <= k; ++pos) {
            motion.draw(nullptr, nullptr, 2, 0, 0, pos, k);
            if (pos == k) {
                assert(at.x == 2 * X && at.y == 2 * (Y - 10));
                assert(in.w == 24 && in.h == 34);
                for (int j = 0; j < in.h; ++j)
                    for (int i = 0; i < in.w; ++i) {
                        int x = X + i, y = Y - 10 + j;
                        auto a = atlas[(j + in.y) * pitch + in.x + i],
                             g = atlas[(y + pad) * pitch + x + pad];
                        assert(g == mv_under[y][x]);
                        assert((a ? a : g) == src[y * w + x]);
                    }
            }
        }
}
int main() {
    paint(50);
    check(false, false);
    paint(52);
    check(true);
    paint(55, 2);
    check(true);
    assert(!motion.items[0].between.empty());
    motion.draw(nullptr, nullptr, 2, 0, 0, 1, 2);
    assert(in.w == 48);
    auto mid = &atlas[(in.y + 22) * pitch + in.x];
    assert(!mid[11] && mid[12] && mid[35] && !mid[36]);
    paint(55, 2);
    check(false);
    paint(55, 0);
    check(true);
    paint(58);
    mv_kind[Y + 3][X + 10] = 4;
    check(false);
    paint(60);
    check(false);
    paint(62);
    qol_ui[Y + 18][X + 7] = 1;
    check(false);
    qol_ui[Y + 18][X + 7] = 0;
    paint(64);
    check(false);
    paint(66);
    N = 2;
    check(false);
    N = 1;
    paint(68);
    check(false);
    paint(70);
    check(true);
    paint(72);
    Gen++;
    check(false);
    paint(74);
    check(true);
    paint(85);
    check(false);
    paint(87);
    enabled = 0;
    check(false);
    enabled = 1;
    paint(89);
    check(false);
    paint(91);
    check(true);
    paint(94);
    mv_kind[Y][X - 2] = 4;
    check(false);
    auto clear_bar = [](int top_off, int bot_off) {
        for (int j = top_off; j < bot_off; ++j)
            for (int k = 0; k < 22; ++k)
                mv_kind[Y + j][X + k] = 2;
    };
    // Ambiguous bar: missing Y-4 row only, leaving other bar rows marked 132.
    for (int step = 0; step < 2; ++step) {
        paint(step ? 52 : 50);
        clear_bar(-4, -3);
        motion.collect(src.data(), w, h, 0, 0, step != 0);
        assert(motion.items.empty());
    }
    // Ambiguous bar: single stray remnant in bar zone with no complete bar.
    for (int step = 0; step < 2; ++step) {
        paint(step ? 52 : 50);
        clear_bar(-10, -2);
        mv_kind[Y - 9][X + 5] = 132;
        motion.collect(src.data(), w, h, 0, 0, step != 0);
        assert(motion.items.empty());
    }
    // Ambiguous bar: single stray upper pixel above a complete lower bar.
    for (int step = 0; step < 2; ++step) {
        paint(step ? 52 : 50);
        clear_bar(-10, -6);
        mv_kind[Y - 10][X + 10] = 132;
        motion.collect(src.data(), w, h, 0, 0, step != 0);
        assert(motion.items.empty());
    }
    // Clean case: full two-bar display (eight rows, y-10..y-3).
    paint(50);
    motion.collect(src.data(), w, h, 0, 0, false);
    assert(motion.items.empty());
    paint(52);
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.size() == 1u);
    assert(motion.items[0].bar && motion.items[0].y == Y - 10 && motion.items[0].h == 34 &&
           motion.items[0].dx == 2 && motion.items[0].dy == 0);
    // Clean case: genuine single-bar display (four rows, y-6..y-3).
    paint(50);
    clear_bar(-10, -6);
    motion.collect(src.data(), w, h, 0, 0, false);
    assert(motion.items.empty());
    paint(52);
    clear_bar(-10, -6);
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.size() == 1u);
    assert(motion.items[0].bar && motion.items[0].y == Y - 6 && motion.items[0].h == 30 &&
           motion.items[0].dx == 2 && motion.items[0].dy == 0);
    // Clean case: fully absent bar.
    paint(50);
    clear_bar(-10, -2);
    motion.collect(src.data(), w, h, 0, 0, false);
    assert(motion.items.empty());
    paint(52);
    clear_bar(-10, -2);
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.size() == 1u);
    assert(!motion.items[0].bar && motion.items[0].y == Y && motion.items[0].h == 24 &&
           motion.items[0].dx == 2 && motion.items[0].dy == 0);
    std::mt19937 rnd(1041);
    std::vector<uint32_t> old(48 * 58), now(48 * 58), bt;
    for (int z = 0; z < 20000; z++) {
        int W = 12 + rnd() % 37, H = 12 + rnd() % 37, skip = (z % 2) * 10;
        for (int i = 0; i < W * (H + skip); ++i) {
            old[i] = rnd() % 4;
            now[i] = rnd() % 3 ? rnd() % 4 : old[i];
        }
        if (phase_between(old.data(), now.data(), W, H + skip, skip, bt)) {
            for (int j = 0; j < 2 * W * skip; j++)
                assert(bt[j] == now[j / 2]);
            for (int j = 2 * W * skip; j < 2 * W * (H + skip); j++)
                assert(bt[j] <= 3);
        }
    }
    const struct {
        int hz, total;
    } rates[] = {{59, 60},   {60, 60},   {61, 60},   {120, 120}, {144, 144},
                 {150, 150}, {165, 165}, {180, 180}, {240, 120}};
    for (const auto& entry : rates) {
        DisplayCadence c;
        c.screen(entry.hz);
        assert(c.rate == entry.hz && c.steps >= 2 && c.gap >= 1 &&
               std::gcd(c.steps, c.gap) == 1);
        if (entry.hz == 144)
            assert(c.steps == 24 && c.gap == 5);
        if (entry.hz == 165)
            assert(c.steps == 11 && c.gap == 2);
        if (entry.hz == 180)
            assert(c.steps == 6 && c.gap == 1);
        if (entry.hz == 240)
            assert(c.steps == 4 && c.gap == 1);
        int total = 0, prev_line = 0;
        bool has_prev = false;
        for (int pair = 0; pair < 30; ++pair) {
            const int start = c.first();
            if (entry.hz == 60 || entry.hz == 120 || entry.hz == 150)
                assert(start == 1 && c.gap == 1 && c.steps == entry.hz / 30);
            int count = 0;
            for (int pos = start; pos <= c.steps; pos += c.gap) {
                assert(pos >= 1 && pos <= c.steps);
                const int line = pair * c.steps + pos;
                if (has_prev)
                    assert(line - prev_line == c.gap);
                prev_line = line;
                has_prev = true;
                ++count;
                ++total;
            }
            assert(count >= 1);
            if (entry.hz == 165)
                assert(count == (pair % 2 == 0 ? 6 : 5));
        }
        assert(total == entry.total);
    }
    DisplayCadence same;
    same.screen(165);
    assert(same.first() == 1 && same.phase == 1);
    same.screen(165);
    assert(same.phase == 1);
    assert(same.first() == 2 && same.phase == 0);
    same.screen(144);
    assert(same.steps == 24 && same.gap == 5 && same.phase == 0);
    assert(same.first() == 1 && same.phase == 1);
    same.screen(144);
    assert(same.phase == 1);
    assert(same.first() == 2 && same.phase == 2);
    puts("20,000 pose trials passed.");
    puts("Motion, interpolation endpoints, shape, bar, fog, HUD, overlaps, ID reuse, jumps, and "
         "toggle passed.");
}
