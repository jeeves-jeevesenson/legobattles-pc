// Real MotionImage::read() from lb_tracker.inc wired into MotionLayers:
// ambiguous 3+ unit bar matching, rival gap preservation, depth ordering and non-sprites.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if !__has_include("lb_scene.h")
int main() {
    std::puts("no lb_scene.h");
    return 1;
}
#else
#include "lb_scene.h"

struct {
    uint32_t R[16]{};
} g_cpu;
static constexpr uint32_t kBillboardDrawRet = 0x02000000u;
static bool guest_ptr(uint32_t) { return false; }
static uint32_t unit_blueprint(uint32_t) { return 0; }
static uint8_t bus_read_u8(uint32_t) { return 0; }
static uint16_t bus_read_u16(uint32_t) { return 0; }
static uint32_t bus_read_u32(uint32_t) { return 0; }

static Scene raw_scene;
extern "C" {
int lb_tag_render_get(int* x, int* y) { return *x = 0, *y = 0, 1; }
int lb_band_render() { return 0; }
int lb_band_render_y() { return 0; }
int lb_shown_cam(int* x, int* y) { return *x = 0, *y = 0, 1; }
void nds_gpu3d_scene(Scene& out) { out = raw_scene; }
uint8_t mv_kind[1024][2048];
uint32_t mv_under[1024][2048];
int mv_enabled() { return 1; }
int mv_fast() { return 1; }
int mv_poses() { return 0; }
}
uint8_t qol_ui[1024][2048];
struct SDL_Renderer {};
struct SDL_Texture {};
struct SDL_Rect {
    int x, y, w, h;
};
int SDL_RenderCopy(SDL_Renderer*, SDL_Texture*, SDL_Rect*, SDL_Rect*) { return 0; }

#include "lb_tracker.inc"
#include "lb_motion.inc"

static constexpr int w = 304, h = 195;

static int add_sprite(int l, int t, int sw, int sh, uint32_t depth, uint32_t colour) {
    const int look = int(raw_scene.pixels.size());
    raw_scene.pixels.insert(raw_scene.pixels.end(), sw * sh, colour);
    raw_scene.things.push_back({l, t, l + sw, t + sh, depth, depth, 31, look, -1, 0, -1, 0, 0});
    return int(raw_scene.things.size()) - 1;
}

static void render_frame(std::vector<uint32_t>& fb) {
    fb.assign(w * h, 0xff102030u);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            mv_kind[y][x] = 2;
            mv_under[y][x] = 0xff102030u;
        }
    std::vector<int> idx(raw_scene.things.size());
    for (size_t i = 0; i < idx.size(); ++i)
        idx[i] = int(i);
    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
        return raw_scene.things[a].front > raw_scene.things[b].front;
    });
    for (int k : idx) {
        const auto& s = raw_scene.things[k];
        if (s.look < 0)
            continue;
        const int sw = s.r - s.l, sh = s.b - s.t;
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x) {
                const uint32_t c = raw_scene.pixels[s.look + y * sw + x];
                if (c) {
                    fb[(s.t + y) * w + s.l + x] = c;
                    mv_kind[s.t + y][s.l + x] = 132;
                }
            }
    }
}

int main() {
    (void)&motion_draw;
    (void)&motion_latch;
    std::vector<uint32_t> fb;
    // 1. Three units near u2's stationary bar: u1 and u3 walk +3, u2 and its bar stand still.
    // The 3rd match must not overwrite u2 as rival and slide u2's bar off its head.
    auto setup_three = [&](int x1, int x2, int x3, bool cont) {
        raw_scene.things.clear();
        raw_scene.pixels.clear();
        motion_live.count = 3;
        motion_live.units[0] = {1, x1, 46, 24, 24, x1 * 4096, 46 * 4096};
        motion_live.units[1] = {2, x2, 46, 24, 24, x2 * 4096, 46 * 4096};
        motion_live.units[2] = {3, x3, 46, 24, 24, x3 * 4096, 46 * 4096};
        add_sprite(x1, 46, 24, 24, 920, 0xffaa2222u);
        add_sprite(x2, 46, 24, 24, 910, 0xff22aa22u);
        add_sprite(x3, 46, 24, 24, 900, 0xff2222aau);
        add_sprite(51, 40, 22, 4, 10, 0xff00ff00u); // u2's stationary bar
        render_frame(fb);
        motion_pick(0, 0, 0);
        motion.collect(fb.data(), w, h, 0, 0, cont);
    };
    setup_three(46, 51, 49, false);
    setup_three(49, 51, 52, true);
    for (const auto& p : motion.items)
        assert(!p.bar); // u2's stationary bar must never move
    assert(motion.items.empty());

    // 2. Rival match at a different gap must not overwrite s.part (lower bar stays part 1).
    raw_scene.things.clear();
    raw_scene.pixels.clear();
    motion_live.count = 2;
    motion_live.units[0] = {1, 50, 46, 24, 24, 50 * 4096, 46 * 4096};
    motion_live.units[1] = {2, 50, 50, 24, 24, 50 * 4096, 50 * 4096};
    add_sprite(50, 46, 24, 24, 910, 0xffaa2222u);
    add_sprite(50, 50, 24, 24, 900, 0xff22aa22u);
    const int lower = add_sprite(50, 40, 22, 4, 10, 0xff00ff00u); // gap 2 to u1, gap 6 to u2
    const int upper = add_sprite(50, 36, 22, 4, 10, 0xff00ffffu); // gap 6 to u1
    motion_pick(0, 0, 0);
    const auto* sc = motion_scene();
    assert(sc && sc->things[lower].id == 1 && sc->things[lower].rival == 2 &&
           sc->things[lower].part == 1);
    assert(sc->things[upper].id == 1 && sc->things[upper].part == 2);

    // 3. A 22x4 sprite BEHIND a unit must not be tagged as its bar, and a non-sprite
    // (look < 0) matching a unit's bounds must not be tagged as a unit.
    raw_scene.things.clear();
    raw_scene.pixels.clear();
    motion_live.count = 1;
    motion_live.units[0] = {1, 50, 46, 24, 24, 50 * 4096, 46 * 4096};
    raw_scene.things.push_back({50, 46, 74, 70, 900, 900, 31, -1, -1, 0, -1, 0, 0}); // look < 0
    const int body = add_sprite(50, 46, 24, 24, 900, 0xffaa2222u);
    const int behind_strip = add_sprite(50, 40, 22, 4, 950, 0xff888888u); // behind unit
    motion_pick(0, 0, 0);
    sc = motion_scene();
    assert(sc && sc->things[0].id == -1);
    assert(sc->things[body].id == 1 && sc->things[body].rival == -1);
    assert(sc->things[behind_strip].id == -1 && sc->things[behind_strip].part == 0);

    // 4. Three units on the exact same spot: marked unclear, none moves.
    raw_scene.things.clear();
    raw_scene.pixels.clear();
    motion_live.count = 3;
    motion_live.units[0] = {1, 50, 46, 24, 24, 50 * 4096, 46 * 4096};
    motion_live.units[1] = {2, 50, 46, 24, 24, 50 * 4096, 46 * 4096};
    motion_live.units[2] = {3, 50, 46, 24, 24, 50 * 4096, 46 * 4096};
    add_sprite(50, 46, 24, 24, 900, 0xffaa2222u);
    motion_pick(0, 0, 0);
    sc = motion_scene();
    assert(sc && sc->things[0].id == 1 && sc->things[0].rival == 1);

    // 5. Two nearby units walking together with their own health bars must not alias
    // onto the same seen[part][id & 255] slot (which made bar 1 move backwards or freeze).
    auto check_pair = [&](int sep, int step_x) {
        auto frame = [&](int dx, bool cont) {
            raw_scene.things.clear();
            raw_scene.pixels.clear();
            motion_live.count = 2;
            motion_live.units[0] = {1, 50 + dx, 50, 16, 16, (50 + dx) * 4096, 50 * 4096};
            motion_live.units[1] = {2, 50 + sep + dx, 50, 16, 16, (50 + sep + dx) * 4096,
                                    50 * 4096};
            add_sprite(50 + dx, 50, 16, 16, 900, 0xffaa2222u);
            add_sprite(50 + sep + dx, 50, 16, 16, 890, 0xff2222aau);
            add_sprite(50 + dx, 44, 20, 4, 400, 0xff005500u);
            add_sprite(50 + sep + dx, 44, 20, 4, 390, 0xff00aa00u);
            render_frame(fb);
            motion_pick(0, 0, 0);
            motion.collect(fb.data(), w, h, 0, 0, cont);
        };
        frame(0, false);
        frame(step_x, true);
        assert(motion.items.size() == 4);
        int bar_ids[2]{};
        for (const auto& p : motion.items) {
            assert(p.dx == step_x && p.dy == 0);
            if (p.bar) {
                assert(p.id == 1 || p.id == 2);
                bar_ids[p.id - 1]++;
            }
        }
        assert(bar_ids[0] == 1 && bar_ids[1] == 1);
    };
    check_pair(2, 1);
    check_pair(2, 2);
    check_pair(1, 1);

    // 6. Two bars tied at the exact same x between two nearby units must hold as unclear
    // instead of aliasing, and once the tie clears the remaining bar must move cleanly.
    auto tied = [&](int dx, bool two, bool cont) {
        raw_scene.things.clear();
        raw_scene.pixels.clear();
        motion_live.count = two ? 2 : 1;
        motion_live.units[0] = {1, 50 + dx, 50, 16, 16, (50 + dx) * 4096, 50 * 4096};
        add_sprite(50 + dx, 50, 16, 16, 900, 0xffaa2222u);
        add_sprite(51 + dx, 44, 20, 4, 400, 0xff005500u);
        if (two) {
            motion_live.units[1] = {2, 52 + dx, 50, 16, 16, (52 + dx) * 4096, 50 * 4096};
            add_sprite(52 + dx, 50, 16, 16, 890, 0xff2222aau);
            add_sprite(51 + dx, 44, 20, 4, 390, 0xff00aa00u);
        }
        render_frame(fb);
        motion_pick(0, 0, 0);
        motion.collect(fb.data(), w, h, 0, 0, cont);
    };
    tied(0, true, false);
    tied(1, true, true);
    assert(motion.items.empty());
    tied(2, false, true);
    assert(motion.items.size() == 2);
    for (const auto& p : motion.items)
        assert(p.id == 1 && p.dx == 1 && p.dy == 0);

    std::puts("Tracker bar matching and rival rules passed.");
}
#endif
