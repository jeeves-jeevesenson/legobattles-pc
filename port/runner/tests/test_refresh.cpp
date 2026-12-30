// A resting camera: the finished picture goes to the graphics card as it is, with no copy
// of it in between. A moving camera still builds its picture row by row.
#include <SDL.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <vector>

static constexpr int w = 304, h = 195, pad = 16, pitch = w + 2 * pad;
struct Upload {
    const void* from;
    SDL_Rect rect;
};
static std::vector<Upload> uploads;
static std::vector<uint32_t> card(pitch * 2 * (h + pad + 800));
static int fake;
#if __has_include("lb_scene.h")
#include "lb_scene.h"
#endif

uint8_t qol_ui[1024][2048];
unsigned perf_generated;
bool perf_turbo;
struct FrontendPresentation {
    bool gl_top, separate;
    SDL_Window* windows[1];
    SDL_Renderer* renderers[1];
    void* sample_targets[2];
};
extern "C" {
uint8_t mv_kind[1024][2048];
uint32_t mv_under[1024][2048];
int lb_setting_enhanced() { return 1; }
int mv_enabled() { return 1; }
int mv_fast() { return 1; }
int mv_poses() { return 0; }
int lb_smooth_scroll() { return 1; }
int lb_shown_cam(int*, int*) { return 0; }
int lb_pace_pair_keep() { return 1; }
int lb_fast_pan() { return 1; }
int lb_redraw_overlay(SDL_Renderer*, int, int) { return 1; }
#if __has_include("lb_scene.h")
static Scene test_scene;
static bool have_scene = false;
const Scene* motion_scene() { return have_scene ? &test_scene : nullptr; }
#else
int motion_units(int*, int) { return 0; }
#endif
SDL_Texture* SDL_CreateTexture(SDL_Renderer*, Uint32, int, int, int) {
    return reinterpret_cast<SDL_Texture*>(&fake);
}
void SDL_DestroyTexture(SDL_Texture*) {}
int SDL_SetTextureScaleMode(SDL_Texture*, SDL_ScaleMode) { return 0; }
int SDL_SetTextureBlendMode(SDL_Texture*, SDL_BlendMode) { return 0; }
int SDL_GetRendererOutputSize(SDL_Renderer*, int* a, int* b) { return *a = 2 * w, *b = 2 * h, 0; }
int SDL_UpdateTexture(SDL_Texture*, const SDL_Rect* r, const void* pixels, int bytes) {
    uploads.push_back({pixels, *r});
    for (int y = 0; y < r->h; ++y)
        std::memcpy(&card[(r->y + y) * pitch + r->x], (const char*)pixels + y * bytes, r->w * 4);
    return 0;
}
}
#include "lb_motion.inc"
#include "lb_refresh.inc"

int main() {
    std::vector<uint32_t> now(w * h), before(w * h);
    for (int i = 0; i < w * h; ++i)
        now[i] = 0xff000000u | i * 2654435761u >> 8, before[i] = now[i] ^ 0x10101;
    PanDisplay p;
    p.ren = reinterpret_cast<SDL_Renderer*>(&fake);
    p.allow = true;
    p.period = 1;
    p.hz = 165;
    p.cadence.screen(165);
    p.remember(w, h);
    assert(p.prepare(now.data(), before.data(), w, h, 0, 0));
    // One upload of the field itself. No second copy of it, no rows of the margin.
    assert(uploads.size() == 1 && uploads[0].from == now.data());
    assert(uploads[0].rect.x == pad && uploads[0].rect.y == pad && uploads[0].rect.w == w &&
           uploads[0].rect.h == h);
    for (int y = 0; y < h; ++y)
        assert(!std::memcmp(&card[(y + pad) * pitch + pad], &now[y * w], w * 4));
#if __has_include("lb_scene.h")
    // Resting camera with a moving unit (the runtime path from smooth_field):
    // direct upload of the field itself, plus a second upload for only the cutout strip.
    {
        auto build = [&](int ux, int uy) {
            std::vector<uint32_t> frame(w * h);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const uint32_t bg = 0xff000000u | ((x * 31 + y * 17) & 255) << 16 |
                                        (x & 255) << 8 | (y & 255);
                    frame[y * w + x] = bg;
                    mv_kind[y][x] = 2;
                    mv_under[y][x] = bg;
                }
            test_scene.things.clear();
            test_scene.pixels.assign(24 * 24, 0xff224466u);
            test_scene.things.push_back(
                {ux, uy, ux + 24, uy + 24, 900, 900, 31, 0, 1, 0, -1, ux * 4096, uy * 4096});
            for (int y = uy; y < uy + 24; ++y)
                for (int x = ux; x < ux + 24; ++x) {
                    frame[y * w + x] = 0xff224466u;
                    mv_kind[y][x] = 132;
                }
            return frame;
        };
        have_scene = true;
        auto f1 = build(50, 46);
        motion.collect(f1.data(), w, h, 0, 0, false);
        auto f2 = build(52, 46);
        motion.collect(f2.data(), w, h, 0, 0, true);
        assert(motion.items.size() == 1);
        uploads.clear();
        assert(p.prepare(f2.data(), f1.data(), w, h, 0, 0));
        assert(uploads.size() == 2);
        assert(uploads[0].from == f2.data() && uploads[0].rect.x == pad &&
               uploads[0].rect.y == pad && uploads[0].rect.w == w && uploads[0].rect.h == h);
        assert(uploads[1].from != f2.data() && uploads[1].rect.x == 0 &&
               uploads[1].rect.y == h + 2 * pad && uploads[1].rect.w == pitch &&
               uploads[1].rect.h > 0);
        for (int y = 0; y < h; ++y)
            assert(!std::memcmp(&card[(y + pad) * pitch + pad], &f2[y * w], w * 4));
        have_scene = false;
        motion.reset();
    }
#endif
    // The camera moves by one pixel: the old way, the field is made row by row.
    uploads.clear();
    assert(p.prepare(now.data(), before.data(), w, h, 1, 0));
    assert(uploads.size() == 1 && uploads[0].from != now.data() && !uploads[0].rect.y);
    for (int y = 0; y < h; ++y)
        assert(!std::memcmp(&card[(y + pad) * pitch + pad], &now[y * w], w * 4));
    std::puts("A resting camera uploads the finished picture as it is.");
}
