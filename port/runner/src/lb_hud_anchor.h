#pragma once

// Keep scaled battle HUD boxes anchored to their nearest window corner so
// stacked controls grow away from the corner instead of overlapping.

#include <algorithm>

struct HudShift {
    int dx;
    int dy;
};

static inline HudShift hud_corner_shift(int sx0, int sx1, int y0, int y1,
                                        int dx, int dy, float sc,
                                        int lim_x0, int lim_x1,
                                        int lim_y0, int lim_y1) {
    if (sc <= 1.01f) return {dx, dy};
    const int bw = sx1 - sx0;
    const int bh = y1 - y0;
    const int dw = (int)(bw * sc);
    const int dh = (int)(bh * sc);
    if (dw <= 0 || dh <= 0) return {dx, dy};

    const int left = sx0 + dx;
    const int right = sx1 + dx;
    const int top = y0 + dy;
    const int bottom = y1 + dy;

    int new_top, new_bottom;
    if (top + bottom < lim_y0 + lim_y1) {
        new_top = lim_y0 + (int)(std::max(0, top - lim_y0) * sc);
        new_bottom = new_top + dh;
    } else {
        new_bottom = lim_y1 - (int)(std::max(0, lim_y1 - bottom) * sc);
        new_top = new_bottom - dh;
    }

    int new_left, new_right;
    if (dx > 0) {
        new_right = lim_x1 - (int)(std::max(0, lim_x1 - right) * sc);
        new_left = new_right - dw;
    } else {
        new_left = lim_x0 + (int)(std::max(0, left - lim_x0) * sc);
        new_right = new_left + dw;
    }

    if (new_right > lim_x1) {
        new_right = lim_x1;
        new_left = new_right - dw;
    }
    if (new_left < lim_x0) {
        new_left = lim_x0;
        new_right = new_left + dw;
    }

    if (new_bottom > lim_y1) {
        new_bottom = lim_y1;
        new_top = new_bottom - dh;
    }
    if (new_top < lim_y0) {
        new_top = lim_y0;
        new_bottom = new_top + dh;
    }

    const int out_dy = new_bottom - y1;
    const int out_dx = (dx > 0) ? std::max(1, new_right - sx1)
                                : std::min(0, new_left - sx0);
    return {out_dx, out_dy};
}
