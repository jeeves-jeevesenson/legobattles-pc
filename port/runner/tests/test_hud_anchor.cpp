#include "lb_hud_anchor.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

static int g_failures = 0;

static void check(bool ok, const char* fmt, ...) {
    if (ok) return;
    ++g_failures;
    std::fprintf(stderr, "FAIL: ");
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
    std::fprintf(stderr, "\n");
}

struct Rect {
    int x0;
    int x1;
    int y0;
    int y1;
};

static Rect drawn_rect(int sx0, int sx1, int y0, int y1, HudShift s, float sc) {
    const int dw = (int)((sx1 - sx0) * sc);
    const int dh = (int)((y1 - y0) * sc);
    const int rx0 = (s.dx > 0) ? (sx1 + s.dx - dw) : (sx0 + s.dx);
    const int ry1 = y1 + s.dy;
    return {rx0, rx0 + dw, ry1 - dh, ry1};
}

static HudShift earlier_shift(int sx0, int sx1, int y0, int y1,
                              int dx, int dy, float sc,
                              int lim_x0, int lim_x1,
                              int lim_y0, int lim_y1) {
    if (sc <= 1.01f) return {dx, dy};
    const int bw = sx1 - sx0, bh = y1 - y0;
    const int dw = (int)(bw * sc), dh = (int)(bh * sc);
    if (dw <= 0 || dh <= 0) return {dx, dy};
    if (dx > 0) {
        const int x0 = sx1 + dx - dw;
        if (x0 < lim_x0) dx += lim_x0 - x0;
    } else {
        const int x1 = sx0 + dx + dw;
        if (x1 > lim_x1) dx -= x1 - lim_x1;
        if (sx0 + dx < lim_x0) dx = lim_x0 - sx0;
    }
    const int ry0 = y1 + dy - dh;
    if (ry0 < lim_y0) dy += lim_y0 - ry0;
    if (y1 + dy > lim_y1) dy = lim_y1 - y1;
    return {dx, dy};
}

using ShiftFn = HudShift (*)(int, int, int, int, int, int, float, int, int, int, int);

static void test_top_pair(ShiftFn fn, const char* label,
                          int sx0, int sx1, int y_top, int dx,
                          int lim_x0, int lim_x1, int lim_y0, int lim_y1) {
    const HudShift id0 = fn(sx0, sx1, y_top, y_top + 16, dx, 0, 1.0f,
                            lim_x0, lim_x1, lim_y0, lim_y1);
    const HudShift id1 = fn(sx0, sx1, y_top + 16, y_top + 32, dx, 0, 1.0f,
                            lim_x0, lim_x1, lim_y0, lim_y1);
    check(id0.dx == dx && id0.dy == 0 && id1.dx == dx && id1.dy == 0,
          "%s sc=1 changed shifts", label);

    const float scales[] = {1.25f, 1.6f, 2.0f, 3.0f};
    for (float sc : scales) {
        const HudShift s0 = fn(sx0, sx1, y_top, y_top + 16, dx, 0, sc,
                               lim_x0, lim_x1, lim_y0, lim_y1);
        const HudShift s1 = fn(sx0, sx1, y_top + 16, y_top + 32, dx, 0, sc,
                               lim_x0, lim_x1, lim_y0, lim_y1);
        const Rect r0 = drawn_rect(sx0, sx1, y_top, y_top + 16, s0, sc);
        const Rect r1 = drawn_rect(sx0, sx1, y_top + 16, y_top + 32, s1, sc);
        check(r0.y0 == lim_y0, "%s sc=%.2f upper y0=%d != %d", label, sc, r0.y0, lim_y0);
        check(r0.y1 <= r1.y0, "%s sc=%.2f overlap [%d,%d] vs [%d,%d]",
              label, sc, r0.y0, r0.y1, r1.y0, r1.y1);
        check(r1.y0 - r0.y1 <= 1, "%s sc=%.2f gap=%d > 1", label, sc, r1.y0 - r0.y1);
        if (dx > 0) {
            check(s0.dx > 0 && s1.dx > 0 && r0.x1 == lim_x1 && r1.x1 == lim_x1,
                  "%s sc=%.2f right anchor x1=(%d,%d) lim=%d", label, sc, r0.x1, r1.x1, lim_x1);
        } else {
            check(s0.dx <= 0 && s1.dx <= 0 && r0.x0 == lim_x0 && r1.x0 == lim_x0,
                  "%s sc=%.2f left anchor x0=(%d,%d) lim=%d", label, sc, r0.x0, r1.x0, lim_x0);
        }
    }
}

static void test_bottom_pair(ShiftFn fn, const char* label,
                             int sx0, int sx1, int y_bot, int dx,
                             int lim_x0, int lim_x1, int lim_y0, int lim_y1) {
    const HudShift id_lo = fn(sx0, sx1, y_bot - 16, y_bot, dx, 0, 1.0f,
                              lim_x0, lim_x1, lim_y0, lim_y1);
    const HudShift id_hi = fn(sx0, sx1, y_bot - 32, y_bot - 16, dx, 0, 1.0f,
                              lim_x0, lim_x1, lim_y0, lim_y1);
    check(id_lo.dx == dx && id_lo.dy == 0 && id_hi.dx == dx && id_hi.dy == 0,
          "%s sc=1 changed shifts", label);

    const float scales[] = {1.25f, 1.6f, 2.0f, 3.0f};
    for (float sc : scales) {
        const HudShift s_lo = fn(sx0, sx1, y_bot - 16, y_bot, dx, 0, sc,
                                 lim_x0, lim_x1, lim_y0, lim_y1);
        const HudShift s_hi = fn(sx0, sx1, y_bot - 32, y_bot - 16, dx, 0, sc,
                                 lim_x0, lim_x1, lim_y0, lim_y1);
        const Rect r_lo = drawn_rect(sx0, sx1, y_bot - 16, y_bot, s_lo, sc);
        const Rect r_hi = drawn_rect(sx0, sx1, y_bot - 32, y_bot - 16, s_hi, sc);
        check(r_lo.y1 == lim_y1, "%s sc=%.2f lower y1=%d != %d", label, sc, r_lo.y1, lim_y1);
        check(r_hi.y1 <= r_lo.y0, "%s sc=%.2f overlap [%d,%d] vs [%d,%d]",
              label, sc, r_hi.y0, r_hi.y1, r_lo.y0, r_lo.y1);
        check(r_lo.y0 - r_hi.y1 <= 1, "%s sc=%.2f gap=%d > 1", label, sc, r_lo.y0 - r_hi.y1);
        if (dx > 0) {
            check(s_lo.dx > 0 && s_hi.dx > 0 && r_lo.x1 == lim_x1 && r_hi.x1 == lim_x1,
                  "%s sc=%.2f right anchor x1=(%d,%d) lim=%d", label, sc, r_lo.x1, r_hi.x1, lim_x1);
        } else {
            check(s_lo.dx <= 0 && s_hi.dx <= 0 && r_lo.x0 == lim_x0 && r_hi.x0 == lim_x0,
                  "%s sc=%.2f left anchor x0=(%d,%d) lim=%d", label, sc, r_lo.x0, r_hi.x0, lim_x0);
        }
    }
}

static void test_right_horiz_pair(ShiftFn fn) {
    const int lim_x0 = 0, lim_x1 = 1356, lim_y0 = 0, lim_y1 = 768;
    const int dx = 400;
    const HudShift id_r = fn(940, 956, 0, 16, dx, 0, 1.0f, lim_x0, lim_x1, lim_y0, lim_y1);
    const HudShift id_l = fn(924, 940, 0, 16, dx, 0, 1.0f, lim_x0, lim_x1, lim_y0, lim_y1);
    check(id_r.dx == dx && id_r.dy == 0 && id_l.dx == dx && id_l.dy == 0,
          "right-horiz sc=1 changed shifts");

    const float scales[] = {1.25f, 1.6f, 2.0f, 3.0f};
    for (float sc : scales) {
        const HudShift s_r = fn(940, 956, 0, 16, dx, 0, sc, lim_x0, lim_x1, lim_y0, lim_y1);
        const HudShift s_l = fn(924, 940, 0, 16, dx, 0, sc, lim_x0, lim_x1, lim_y0, lim_y1);
        const Rect r_r = drawn_rect(940, 956, 0, 16, s_r, sc);
        const Rect r_l = drawn_rect(924, 940, 0, 16, s_l, sc);
        check(s_r.dx > 0 && s_l.dx > 0, "right-horiz sc=%.2f sign flipped", sc);
        check(r_r.x1 == lim_x1, "right-horiz sc=%.2f right x1=%d != %d", sc, r_r.x1, lim_x1);
        check(r_l.x1 <= r_r.x0, "right-horiz sc=%.2f overlap [%d,%d] vs [%d,%d]",
              sc, r_l.x0, r_l.x1, r_r.x0, r_r.x1);
        check(r_r.x0 - r_l.x1 <= 1, "right-horiz sc=%.2f gap=%d > 1", sc, r_r.x0 - r_l.x1);
    }
}

static void test_grid(ShiftFn fn, int lim_x0, int lim_x1, int lim_y0, int lim_y1) {
    const int sizes[][2] = {{16, 16}, {64, 24}, {200, 48}};
    const int dxs[] = {0, -100, 100};
    const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f};

    for (const auto& sz : sizes) {
        const int bw = sz[0], bh = sz[1];
        const int max_x = lim_x1 - bw;
        const int max_y = lim_y1 - bh;
        for (int x = lim_x0; x <= max_x;) {
            for (int y = lim_y0; y <= max_y;) {
                for (int dx : dxs) {
                    const int sx0 = x - dx;
                    const int sx1 = sx0 + bw;
                    for (float sc : scales) {
                        const HudShift s = fn(sx0, sx1, y, y + bh, dx, 0, sc,
                                              lim_x0, lim_x1, lim_y0, lim_y1);
                        if (dx > 0) {
                            check(s.dx > 0,
                                  "grid sign (>0 -> %d) x=%d y=%d bw=%d sc=%.2f",
                                  s.dx, x, y, bw, sc);
                        } else {
                            check(s.dx <= 0,
                                  "grid sign (<=0 -> %d) x=%d y=%d bw=%d sc=%.2f",
                                  s.dx, x, y, bw, sc);
                        }
                        const Rect r = drawn_rect(sx0, sx1, y, y + bh, s, sc);
                        const int dw = (int)(bw * sc);
                        const int dh = (int)(bh * sc);
                        if (dw <= lim_x1 - lim_x0) {
                            const bool left_pin = (dx <= 0 && s.dx == 0 && sx0 < lim_x0);
                            const bool right_pin = (dx > 0 && s.dx == 1 && sx1 + 1 > lim_x1);
                            if (!left_pin) {
                                check(r.x0 >= lim_x0,
                                      "grid x0=%d < %d (x=%d dx=%d bw=%d sc=%.2f)",
                                      r.x0, lim_x0, x, dx, bw, sc);
                            }
                            if (!right_pin) {
                                check(r.x1 <= lim_x1,
                                      "grid x1=%d > %d (x=%d dx=%d bw=%d sc=%.2f)",
                                      r.x1, lim_x1, x, dx, bw, sc);
                            }
                        }
                        if (dh <= lim_y1 - lim_y0) {
                            check(r.y0 >= lim_y0 && r.y1 <= lim_y1,
                                  "grid y=[%d,%d] out of [%d,%d] (y=%d bh=%d sc=%.2f)",
                                  r.y0, r.y1, lim_y0, lim_y1, y, bh, sc);
                        }
                    }
                }
                if (y == max_y) break;
                y = std::min(max_y, y + 96);
            }
            if (x == max_x) break;
            x = std::min(max_x, x + 128);
        }
    }
}

int main(int argc, char** argv) {
    const bool use_earlier = (argc > 1 && std::strcmp(argv[1], "earlier") == 0);
    const ShiftFn fn = use_earlier ? earlier_shift : hud_corner_shift;

    test_top_pair(fn, "top-left", 0, 16, 0, 0, 0, 1364, 0, 768);
    test_bottom_pair(fn, "bottom-left", 0, 16, 768, 0, 0, 1364, 0, 768);
    test_top_pair(fn, "top-right", 940, 956, 0, 400, 0, 1356, 0, 768);
    test_bottom_pair(fn, "bottom-right", 940, 956, 768, 400, 0, 1356, 0, 768);
    test_right_horiz_pair(fn);

    test_grid(fn, 0, 1364, 0, 768);

    // Visible region that does not start at (0, 0).
    test_top_pair(fn, "offset-top-left", 40, 56, 24, 0, 40, 1324, 24, 744);
    test_bottom_pair(fn, "offset-bottom-right", 908, 924, 744, 400, 40, 1324, 24, 744);
    test_grid(fn, 40, 1324, 24, 744);
    {
        // A left-anchored box starting before lim_x0 keeps dx <= 0.
        const HudShift s = fn(20, 36, 24, 40, 0, 0, 2.0f, 40, 1324, 24, 744);
        check(s.dx <= 0, "offset sign limit flipped dx=%d", s.dx);
    }

    if (g_failures > 0) {
        std::printf("%d failed\n", g_failures);
        return 1;
    }
    return 0;
}
