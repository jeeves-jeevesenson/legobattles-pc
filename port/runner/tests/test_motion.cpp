// Every scene is drawn twice: once as the display puts a picture between two steps
// together, and once from scratch with all units at that place. Both must be equal.
#include <vector>
#include <random>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cassert>
#include <cstring>
#include <map>
#include <numeric>
#include <chrono>
struct SDL_Renderer {};
struct SDL_Texture {};
struct SDL_Rect {
    int x, y, w, h;
};
static constexpr int w = 304, h = 195, pad = 16, pitch = w + 2 * pad;
static std::vector<uint32_t> src(w* h), atlas, screen;
static int zoom = 2;
static SDL_Rect in;
int SDL_RenderCopy(SDL_Renderer*, SDL_Texture*, SDL_Rect* f, SDL_Rect* t) {
    in = *f;
    for (int y = std::max(0, t->y); y < std::min(h * zoom, t->y + t->h); ++y)
        for (int x = std::max(0, t->x); x < std::min(w * zoom, t->x + t->w); ++x) {
            const auto c = atlas[(f->y + (y - t->y) * f->h / t->h) * pitch + f->x +
                                 (x - t->x) * f->w / t->w];
            if (c >> 24)
                screen[y * w * zoom + x] = c;
        }
    return 0;
}
uint8_t qol_ui[1024][2048];
#include "lb_motion.inc"
uint8_t mv_kind[1024][2048];
uint32_t mv_under[1024][2048];
static int enabled = 1, poses = 0;
extern "C" int mv_enabled() { return enabled; }
extern "C" int mv_fast() { return 1; }
extern "C" int mv_poses() { return poses; }

enum Kind { unit, bar, sprite, model, glass, fog, button };
struct Thing {
    Kind kind;
    int id, x, y, w, h, depth; // the smaller depth covers
    int look = 0;              // which picture
    int row = 0;               // of a bar: 1 lower, 2 upper
    int rival = -1;
    int sway = 0; // the sprite is drawn beside the unit's place
};
static std::vector<Thing> things;
static int cam_x = 0, cam_y = 0;
// A figure with gaps, so that whatever is behind it shows through.
static uint32_t pixel(const Thing& t, int x, int y) {
    const uint32_t body = 0xff000000u | (t.id * 40503u + t.look * 977u) << 8 | (y * 7 + x / 3);
    switch (t.kind) {
    case unit:
        return x > 2 + y % 3 && x < t.w - 3 && y > 1 && (x + y) % 11 ? body : 0;
    case sprite:
        return x > y / 4 && x < t.w - y / 4 ? body | 0x400000u : 0;
    case model:
        return body | 0x400000u;
    default:
        return body;
    }
}
static uint32_t ground(int x, int y) {
    x += cam_x, y += cam_y;
    return 0xff000000u | ((x * 31 + y * 17) & 255) << 16 | (x & 255) << 8 | (y & 255);
}
// The whole scene at one zoom, each unit moved back by its part of the step.
static std::vector<uint32_t> picture(int k, const std::map<int, std::pair<int, int>>& back,
                                     int sx = 0, int sy = 0) {
    std::vector<uint32_t> out(w * k * h * k);
    std::vector<Thing> list(things.rbegin(), things.rend()); // at one depth the first covers
    std::stable_sort(list.begin(), list.end(),
                     [](const Thing& a, const Thing& b) { return a.depth > b.depth; });
    for (int y = 0; y < h * k; ++y)
        for (int x = 0; x < w * k; ++x)
            out[y * w * k + x] = ground((x - sx + 64 * k) / k - 64, (y - sy + 64 * k) / k - 64);
    for (const auto& t : list) {
        int bx = 0, by = 0;
        if (auto it = back.find(t.kind == bar ? t.id + 1000 * t.row : t.id);
            (t.kind == unit || t.kind == bar) && it != back.end())
            bx = it->second.first, by = it->second.second;
        for (int y = 0; y < t.h * k; ++y)
            for (int x = 0; x < t.w * k; ++x) {
                const int px = (t.x + t.sway - cam_x) * k + sx - bx + x,
                          py = (t.y - cam_y) * k + sy - by + y;
                if (px < 0 || py < 0 || px >= w * k || py >= h * k)
                    continue;
                auto& to = out[py * w * k + px];
                const auto c = pixel(t, x / k, y / k);
                if (t.kind == glass)
                    to = 0xff000000u | ((to & 0xfefefeu) + (c & 0xfefefeu)) / 2;
                else if (c)
                    to = c;
            }
    }
    return out;
}
#if __has_include("lb_scene.h")
static Scene scene;
static bool lost = false;
extern "C" const Scene* motion_scene() { return lost ? nullptr : &scene; }
#endif
extern "C" int motion_units(int* r, int) {
    int n = 0;
    for (const auto& t : things)
        if (t.kind == unit) {
            const int row[7] = {t.id, 0, 0, t.x, t.y, t.x + t.w, t.y + t.h};
            std::copy_n(row, 7, r + 7 * n++);
        }
    return n;
}
// What the game and the compositor know after a step.
static void paint() {
    src = picture(1, {});
    std::memset(qol_ui, 0, sizeof qol_ui);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            mv_kind[y][x] = 2;
            mv_under[y][x] = ground(x, y);
            for (const auto& t : things) {
                const int i = x + cam_x - t.x - t.sway, j = y + cam_y - t.y;
                if (i < 0 || j < 0 || i >= t.w || j >= t.h || !pixel(t, i, j))
                    continue;
                auto& kind = mv_kind[y][x];
                if (t.kind == button)
                    qol_ui[y][x] = 1;
                else if (t.kind == fog)
                    kind = 4;
                else if (kind != 4 && kind != 132)
                    kind = t.kind == glass ? 1 : 132;
            }
        }
#if __has_include("lb_scene.h")
    scene.things.clear();
    scene.pixels.clear();
    for (const auto& t : things) {
        if (t.kind == fog || t.kind == button)
            continue;
        const int l = t.x + t.sway;
        SceneThing s{l,
                     t.y,
                     l + t.w,
                     t.y + t.h,
                     uint32_t(t.depth),
                     uint32_t(t.depth),
                     t.kind == glass ? 15 : 31,
                     -1,
                     t.kind == unit || t.kind == bar ? t.id : -1,
                     t.row,
                     t.rival,
                     t.x * 4096 + 700,
                     t.y * 4096 + 3000};
        if (t.kind != glass && t.kind != model) {
            s.look = scene.pixels.size();
            for (int y = 0; y < t.h; ++y)
                for (int x = 0; x < t.w; ++x)
                    scene.pixels.push_back(pixel(t, x, y));
        }
        scene.things.push_back(s);
    }
#endif
}
static std::map<int, std::pair<int, int>> places; // of the units, one step ago
// A step of the game. Returns which units got pictures in between, after checking them.
static std::vector<int> step(bool cont = true, int scroll_x = 0, int scroll_y = 0) {
    paint();
    motion.collect(src.data(), w, h, cam_x, cam_y, cont);
    std::map<int, std::pair<int, int>> way;
    std::vector<int> ids;
    for (const auto& p : motion.items) {
        const int row = !p.bar ? 0 : p.y + cam_y;
        int part = 0;
        for (const auto& t : things)
            if (p.bar && t.kind == bar && t.id == p.id && t.y == row)
                part = t.row;
        way[p.id + 1000 * part] = {p.dx, p.dy};
        if (p.bar)
            continue;
        ids.push_back(p.id);
        // Exactly the way the unit went, whatever its sprite does.
        for (const auto& t : things)
            if (t.kind == unit && t.id == p.id) {
                const auto from = places.at(t.id);
                assert(p.dx == t.x - from.first && p.dy == t.y - from.second);
            }
    }
    std::sort(ids.begin(), ids.end());
    places.clear();
    for (const auto& t : things)
        if (t.kind == unit)
            places[t.id] = {t.x, t.y};
    atlas.assign(pitch * (2 * h + 2 * pad + 768), 0xffff00ffu); // left over from before
    for (int y = -pad; y < h + pad; ++y)
        for (int x = -pad; x < w + pad; ++x)
            atlas[(y + pad) * pitch + x + pad] =
                src[std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)];
    int used = h + 2 * pad;
    const bool packed = motion.pack(atlas.data(), pitch, pad, h, used, src.data(), w);
    assert(packed && used <= 2 * h + 2 * pad + 768);
    static int count = 0;
    const int k = 1 + ++count % 3, steps = count % 2 ? 2 : 5;
    const int mx = scroll_x ? 8 * k : 0, my = scroll_y ? 8 * k : 0;
    zoom = k;
    for (int pos = 1; pos <= steps; ++pos) {
        const auto rest = [&](int d) {
            return int(std::lround(d * k * double(steps - pos) / steps));
        };
        const int sx = rest(scroll_x), sy = rest(scroll_y);
        screen.assign(w * k * h * k, 0);
        SDL_Rect world{0, 0, w + 2 * pad, h + 2 * pad};
        SDL_Rect to{sx - pad * k, sy - pad * k, world.w * k, world.h * k};
        SDL_RenderCopy(nullptr, nullptr, &world, &to);
        motion.draw(nullptr, nullptr, k, sx, sy, pos, steps);
        std::map<int, std::pair<int, int>> back;
        for (const auto& [id, d] : way)
            back[id] = {rest(d.first), rest(d.second)};
        const auto want = picture(k, back, sx, sy);
        for (int y = my; y < h * k - my; ++y)
            for (int x = mx; x < w * k - mx; ++x)
                if (const int i = y * w * k + x; screen[i] != want[i]) {
                    std::fprintf(stderr, "zoom %d, %d/%d: %x at %d,%d instead of %x\n", k, pos,
                                 steps, screen[i], x, y, want[i]);
                    std::abort();
                }
    }
    return ids;
}
static void expect(const char* name, const std::vector<int>& got, const std::vector<int>& want) {
    if (got == want)
        return;
    std::fprintf(stderr, "%s: %zu units moved, expected %zu\n", name, got.size(), want.size());
    std::exit(1);
}
static void walk(int k, int dx, int dy) { things[k].x += dx, things[k].y += dy; }
// Forgets the previous scene, then shows this one for the first time.
static void begin(std::vector<Thing> list) {
    things = std::move(list);
    cam_x = cam_y = 0;
    expect("first picture", step(false), {});
}
static void scenes() {
    // The simple case: one unit in the open, also with a turn, a stop and a new start.
    begin({{unit, 1, 50, 46, 24, 24, 900}});
    walk(0, 2, 0);
    expect("alone", step(), {1});
    expect("standing", step(), {});
    walk(0, -3, 1);
    things[0].look = 1;
    expect("turned", step(), {1});
    // A turn or a blow moves the sprite, not the unit. It must not slide.
    things[0].sway = 4;
    expect("turned on the spot", step(), {});
    walk(0, 2, 0);
    things[0].sway = -1;
    expect("turned while walking", step(), {1});
    // Two overlapping units, the same way.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 58, 52, 24, 24, 850}});
    walk(0, 2, 1), walk(1, 2, 1);
    expect("together", step(), {1, 2});
    // Two units crossing, then one that passes a standing one in front and behind.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 60, 50, 24, 24, 860}});
    for (int i = 0; i < 6; ++i) {
        walk(0, 3, 0), walk(1, -2, -1);
        expect("crossing", step(), {1, 2});
    }
    for (int k : {0, 1}) {
        begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 60, 50, 24, 24, 860}});
        for (int i = 0; i < 6; ++i) {
            walk(k, 3 - 5 * k, 1);
            expect("passing", step(), {k + 1});
        }
    }
    // Trees and buildings: a sprite with a known picture and a model without one.
    for (Kind kind : {sprite, model}) {
        begin({{unit, 1, 50, 46, 24, 24, 900}, {kind, 70, 66, 30, 40, 44, 800}});
        for (int i = 0; i < 12; ++i) {
            walk(0, 3, 0);
            expect("behind a tree", step(), {1});
        }
    }
    begin({{unit, 1, 50, 46, 24, 24, 900}, {sprite, 70, 66, 30, 40, 44, 950}});
    for (int i = 0; i < 12; ++i) {
        walk(0, 3, 0);
        expect("in front of a tree", step(), {1});
    }
    // Nothing is known of a model behind a unit: that unit waits, its neighbour does not.
    begin({{unit, 1, 66, 46, 24, 24, 900},
           {unit, 2, 50, 50, 24, 24, 860},
           {model, 70, 80, 30, 40, 44, 950}});
    walk(0, 2, 0), walk(1, -2, 0);
    expect("in front of a model", step(), {2});
    // Under a button, as long as the camera rests.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {button, 80, 62, 40, 30, 60, 0}});
    for (int i = 0; i < 10; ++i) {
        walk(0, 3, 1);
        expect("under a button", step(), {1});
    }
    // Half in the fog, on the way in and out.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {fog, 81, 64, 30, 60, 60, 1}});
    for (int i = 0; i < 8; ++i) {
        walk(0, i < 4 ? 3 : -3, 1);
        expect("fog", step(), {1});
    }
    // One arrives, one goes, one is replaced by another in the same slot.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 60, 50, 24, 24, 860}});
    walk(0, 2, 0), walk(1, 2, 0);
    things.push_back({unit, 3, 66, 54, 24, 24, 840});
    expect("arrival", step(), {1, 2});
    for (int k : {0, 1, 2})
        walk(k, 2, 0);
    expect("after the arrival", step(), {1, 2, 3});
    things.erase(things.begin());
    walk(0, 2, 0), walk(1, 2, 0);
    expect("departure", step(), {2, 3});
    things[0].id += 256;
    walk(0, 2, 0), walk(1, 2, 0);
    expect("slot used again", step(), {3});
    // At the edge of the picture.
    begin({{unit, 1, 4, 3, 24, 24, 900}, {unit, 2, w - 27, h - 26, 24, 24, 860}});
    walk(0, -3, -3), walk(1, 2, 2);
    expect("edge", step(), {1, 2});
    // Health bars go along, by their own rounded steps, over everybody's heads.
    begin({{unit, 1, 50, 46, 24, 24, 900},
           {bar, 1, 49, 40, 22, 4, 10, 0, 1},
           {bar, 1, 49, 36, 22, 4, 10, 1, 2},
           {unit, 2, 56, 26, 24, 24, 950}});
    walk(0, 3, 0), walk(1, 2, 0), walk(2, 3, 0), walk(3, 1, 1);
    expect("bars", step(), {1, 2});
    assert(motion.items.size() == 4);
    walk(0, 1, 0), walk(1, 2, 0), walk(2, 1, 0);
    things[1].w = 23;
    expect("bars again", step(), {1});
    // The bar passes over a building. What it would uncover there is not known.
    begin({{unit, 1, 50, 46, 24, 24, 900},
           {bar, 1, 49, 40, 22, 4, 3, 0, 1},
           {model, 90, 62, 20, 40, 28, 5},
           {unit, 2, 70, 50, 24, 24, 860}});
    walk(0, 3, 0), walk(1, 3, 0), walk(3, 2, 0);
    expect("bar over a building", step(), {2});
    // Whose bar is it? No matter while both owners go the same way.
    begin({{unit, 1, 50, 46, 24, 24, 900},
           {unit, 2, 51, 46, 24, 24, 900},
           {bar, 1, 50, 40, 22, 4, 10, 0, 1, 2},
           {unit, 3, 70, 50, 24, 24, 860}});
    for (int k : {0, 1, 2, 3})
        walk(k, 2, 0);
    expect("shared bar", step(), {1, 2, 3});
    walk(0, 2, 0), walk(1, 1, 0), walk(2, 2, 0), walk(3, 1, 0);
    expect("unclear bar", step(), {3});
    // The camera moves as well.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 58, 52, 24, 24, 850}});
    cam_x += 3, cam_y += 1;
    walk(0, 2, 1), walk(1, -2, 0);
    expect("camera", step(true, 3, 1), {1, 2});
    // Then the ground under a button and past the edge is a matter of the last picture.
    begin({{unit, 1, 50, 46, 24, 24, 900},
           {unit, 2, 2, 52, 24, 24, 850},
           {unit, 3, 150, 52, 24, 24, 850},
           {button, 80, 70, 50, 30, 30, 0}});
    cam_x += 3;
    for (int k : {0, 1, 2})
        walk(k, 2, 0);
    paint();
    motion.collect(src.data(), w, h, cam_x, cam_y, true);
    assert(motion.items.size() == 1 && motion.items[0].id == 3);
    // Too far, a cut, a switched off setting.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 58, 52, 24, 24, 850}});
    walk(0, 9, 0), walk(1, 2, 0);
    expect("jump", step(), {2});
    walk(0, 2, 0), walk(1, 2, 0);
    expect("cut", step(false), {});
    walk(0, 2, 0);
    enabled = 0;
    expect("off", step(), {});
    enabled = 1;
    walk(0, 2, 0);
    expect("on again", step(), {});
    walk(0, 2, 0);
    expect("and moving", step(), {1});
}
static void refusals() {
#if __has_include("lb_scene.h")
    // Half transparent smoke over a unit holds only that unit.
    begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 58, 52, 24, 24, 850},
           {glass, 70, 44, 40, 12, 12, 10}});
    walk(0, 2, 0), walk(1, 2, 0);
    paint();
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.size() == 1 && motion.items[0].id == 2);
    // The finished picture does not show the unit as its sprite says.
    walk(0, 2, 0), walk(1, 2, 0);
    paint();
    for (int i = 0; i < 40; ++i)
        src[66 * w + 60 + i] ^= 0x10101;
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.empty());
    // A part of the picture that another layer drew (including alpha-blended BG2 fog).
    begin({{unit, 1, 50, 46, 24, 24, 900}, {unit, 2, 90, 52, 24, 24, 850}});
    walk(0, 2, 0), walk(1, 2, 0);
    paint();
    mv_kind[60][60] = 16;
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.size() == 1 && motion.items[0].id == 2);
    walk(0, 2, 0), walk(1, 2, 0);
    paint();
    mv_kind[60][60] = 68;
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.size() == 1 && motion.items[0].id == 2);
    // No scene for this picture.
    walk(0, 2, 0), walk(1, 2, 0);
    lost = true;
    motion.collect(src.data(), w, h, 0, 0, true);
    assert(motion.items.empty());
    lost = false;
    // Fault 1: a health bar moving 9 pixels (unit 7) must neither read stale top indices
    // beyond reach nor miss a background model behind the bar.
    {
        std::vector<Thing> list{{unit, 1, 60, 50, 24, 24, 900},
                                {bar, 1, 58, 44, 22, 4, 10, 0, 1}};
        for (int i = 0; i < 10; ++i)
            list.push_back({sprite, 50 + i, 56, 40, 24, 24, 15 - i});
        begin(list);
        things.resize(2);
        walk(0, 7, 0), walk(1, 9, 0);
        things.push_back({model, 90, 48, 40, 12, 10, 2});
        expect("bar jump oob", step(), {});
    }
    begin({{unit, 1, 60, 50, 24, 24, 900},
           {bar, 1, 58, 44, 22, 4, 10, 0, 1},
           {model, 90, 48, 40, 12, 10, 20}});
    walk(0, 7, 0), walk(1, 9, 0);
    expect("bar jump model", step(), {});
    // While the picture scrolls, a blow throws the sprite far from its unit's way: what
    // stands behind it out there was never looked at, so it stays.
    begin({{unit, 1, 70, 160, 24, 24, 900}, {model, 90, 70, 160, 10, 10, 950}});
    walk(0, 2, 0), things[0].sway = 20, cam_x = 2;
    expect("thrown sprite", step(true, 2), {});
    // Two bars that could be one: what the second leaves behind is no way for the first,
    // also when nobody moved in the step before.
    begin({{unit, 1, 50, 50, 24, 24, 900},
           {bar, 1, 49, 44, 22, 4, 10, 0, 1},
           {unit, 2, 53, 50, 24, 24, 950},
           {bar, 1, 51, 44, 22, 4, 9, 0, 1}});
    things.resize(2);
    walk(0, 1, 0), walk(1, 1, 0);
    expect("bar of another", step(), {1});
    for (const auto& p : motion.items)
        assert(p.dx == 1 && !p.dy);
    // The picture shows the unit behind differently from its sprite. On the way of the
    // front unit that would be taken for something in front of both; beside it, it is fine.
    for (const int edge : {54, 50}) {
        begin({{unit, 1, 50, 50, 24, 24, 900}, {unit, 2, 42, 50, 24, 24, 950}});
        walk(0, 4, 0);
        paint();
        for (int y = 50; y < 74; ++y)
            for (int x = 42; x < edge; ++x)
                if (mv_kind[y][x] == 132)
                    mv_kind[y][x] = 1;
        motion.collect(src.data(), w, h, 0, 0, true);
        assert(motion.items.size() == size_t(edge == 50));
    }
    // Fault 2: translucent smoke on a unit's swept path or transparent border must refuse it.
    begin({{unit, 1, 50, 46, 24, 24, 900},
           {unit, 2, 120, 46, 24, 24, 900},
           {glass, 70, 50, 46, 10, 24, 10}});
    walk(0, 7, 0), walk(1, 2, 0);
    expect("glass on way", step(), {2});
    begin({{unit, 1, 50, 46, 24, 24, 900}, {glass, 70, 50, 46, 5, 24, 10}});
    walk(0, 3, 0);
    expect("glass edge", step(), {});
    // Fault 3: running out of room must never leave a unit moving without its health bar.
    {
        std::vector<Thing> list;
        for (int i = 0; i < 86; ++i) {
            const int x = 16 + (i % 12) * 22, y = 24 + (i / 12) * 20;
            list.push_back({unit, i, x, y, 24, 24, 1500 - i});
        }
        for (int i = 0; i < 86; ++i)
            list.push_back({bar, i, list[i].x, list[i].y - 6, 22, 4, 3, 0, 1});
        begin(list);
        for (auto& t : things)
            t.x += 6, t.y += 6;
        paint();
        motion.collect(src.data(), w, h, 0, 0, true);
        int bodies[86]{}, bars[86]{};
        for (const auto& p : motion.items)
            (p.bar ? bars : bodies)[p.id]++;
        assert(!motion.items.empty() && motion.items.size() < 86 * 2);
        for (int i = 0; i < 86; ++i)
            assert(bodies[i] == bars[i]);
        atlas.assign(pitch * (2 * h + 2 * pad + 768), 0);
        int used = h + 2 * pad;
        assert(motion.pack(atlas.data(), pitch, pad, h, used, src.data(), w));
    }
    // Opaque models (look < 0) sharing a pixel colour with the moving unit or a standing
    // sprite behind it must never get ground holes or have units drawn on top of them.
    {
        auto box_colour = [](int x, int y, int bw, int bh, uint32_t fill, uint32_t edge) {
            return (x == 0 || y == 0 || x == bw - 1 || y == bh - 1) ? edge : fill;
        };
        auto run_model_case = [&](bool with_standing, bool tapered) {
            auto draw_frame = [&](int ux, bool cont) {
                scene.things.clear();
                scene.pixels.clear();
                std::memset(qol_ui, 0, sizeof qol_ui);
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        mv_kind[y][x] = 2;
                        mv_under[y][x] = 0xff208020u;
                        src[y * w + x] = 0xff208020u;
                    }
                auto add_sp = [&](int id, int sx, int sy, int sw, int sh, uint32_t depth,
                                  uint32_t fill, uint32_t edge) {
                    const int off = int(scene.pixels.size());
                    for (int y = 0; y < sh; ++y)
                        for (int x = 0; x < sw; ++x) {
                            const uint32_t c = box_colour(x, y, sw, sh, fill, edge);
                            scene.pixels.push_back(c);
                            if (c) {
                                src[(sy + y) * w + sx + x] = c;
                                mv_kind[sy + y][sx + x] = 132;
                            }
                        }
                    scene.things.push_back({sx, sy, sx + sw, sy + sh, depth, depth, 31, off, id, 0,
                                            -1, sx * 4096, sy * 4096});
                };
                if (with_standing)
                    add_sp(-1, 60, 50, 16, 16, 950, 0xff888888u, 0xff000000u);
                add_sp(1, ux, 50, 16, 16, 900, with_standing ? 0xff0044ffu : 0xffcc2222u,
                       with_standing ? 0xff001166u : 0xff000000u);
                // Opaque front model at (60, 46, 20x24, front=800).
                const uint32_t mf = with_standing ? 0xff888888u : (tapered ? 0xff449944u : 0xffcc2222u);
                const uint32_t me = tapered ? 0xff225522u : 0xff000000u;
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 20; ++x) {
                        if (tapered && (x <= y / 3 || x >= 20 - y / 3))
                            continue;
                        src[(46 + y) * w + 60 + x] = box_colour(x, y, 20, 24, mf, me);
                        mv_kind[46 + y][60 + x] = 132;
                    }
                scene.things.push_back({60, 46, 80, 70, 800, 800, 31, -1, -1, 0, -1, 0, 0});
                motion.collect(src.data(), w, h, 0, 0, cont);
            };
            draw_frame(with_standing ? 54 : 50, false);
            draw_frame(with_standing ? 50 : 54, true);
            assert(motion.items.empty());
        };
        run_model_case(false, false); // Case 2a: moving unit shares colour with opaque front model
        run_model_case(true, false);  // Case 2b: standing sprite behind unit shares colour with model
        run_model_case(false, true);  // Tapered model bbox exposes unit in empty corner
    }
#endif
}
// Tight crowds that walk through each other, past trees, fog and buttons.
static void crowds() {
    std::mt19937 r(77);
    for (int round = 0; round < 25; ++round) {
        std::vector<Thing> list;
        for (int i = 0; i < 40; ++i) {
            const int y = 50 + int(r() % 60);
            list.push_back({unit, i, 60 + int(r() % 120), y, 24, 24, 2000 - 8 * y, int(r() % 3)});
        }
        for (int i = 0; i < 10; ++i)
            list.push_back({bar, i, list[i].x + 1, list[i].y - 6, 22, 4, 3, 0, 1});
        list.push_back({sprite, 90, 100, 60, 40, 44, 2000 - 8 * 80});
        list.push_back({model, 91, 150, 70, 40, 40, 5});
        list.push_back({fog, 92, 60, 40, 20, 30, 1});
        list.push_back({button, 93, 120, 110, 30, 30, 0});
        begin(list);
        for (int i = 0; i < 2; ++i) {
            std::vector<int> want;
            for (int k = 0; k < 40; ++k) {
                const int dx = int(r() % 7) - 3, dy = int(r() % 5) - 2;
                walk(k, dx, dy);
                if (k < 10)
                    walk(40 + k, dx, dy);
                things[k].depth -= 8 * dy;
                // A bar in front of the model keeps its unit where it is.
                const auto& b = things[40 + k % 10];
                const int l = b.x - std::max(dx, 0), t = b.y - std::max(dy, 0);
                const bool held = k < 10 && l < 190 && l + b.w + abs(dx) > 150 && t < 110 &&
                                  t + b.h + abs(dy) > 70;
                if ((dx || dy) && !held)
                    want.push_back(k);
            }
            expect("crowd", step(), want);
        }
    }
}
// "time": 60 units walk about among trees; what the display spends on one step, in
// milliseconds. Built against the old and the new source in turn, 3 runs each.
static int timing() {
    std::mt19937 r(5);
    std::vector<Thing> list;
    for (int i = 0; i < 60; ++i) {
        const int y = 40 + int(r() % 100);
        list.push_back({unit, i, 20 + int(r() % 240), y, 24, 24, 2000 - 8 * y, int(r() % 3)});
    }
    for (int i = 0; i < 6; ++i)
        list.push_back({sprite, 100 + i, 30 + 45 * i, 60 + int(r() % 80), 30, 44, 900});
    begin(list);
    std::vector<uint32_t> card(pitch * (2 * h + 2 * pad + 768));
    for (int run = 0; run < 3; ++run) {
        double spent = 0;
        size_t moved = 0;
        const int steps = 150;
        for (int i = 0; i < steps; ++i) {
            for (int k = 0; k < 60; ++k) {
                auto& t = things[k];
                t.x = std::clamp(t.x + int(r() % 7) - 3, 10, w - 40);
                t.y = std::clamp(t.y + int(r() % 5) - 2, 30, h - 40);
                t.depth = 2000 - 8 * t.y;
            }
            paint(); // the test's own work, not counted
            const auto from = std::chrono::steady_clock::now();
            motion.collect(src.data(), w, h, cam_x, cam_y, true);
            int used = h + 2 * pad;
            motion.pack(card.data(), pitch, pad, h, used, src.data(), w);
            spent += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
            moved += motion.items.size();
        }
        std::printf("%.3f ms a step, %.1f of 60 units moved\n", spent / steps, double(moved) / steps);
    }
    return 0;
}
int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "time"))
        return timing();
    scenes();
    refusals();
    crowds();
    // The leg position changes: a picture of the pose in between, by half pixels.
    poses = 1;
    begin({{unit, 1, 50, 46, 24, 24, 900}});
#if __has_include("lb_scene.h")
    auto pose = [](int shift, bool cont) {
        paint();
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 24; ++x) {
                const int l = 5 + (y > 11 ? shift : 0);
                scene.pixels[y * 24 + x] = x >= l && x < l + 12 ? 0xff777777u : 0;
                const int i = (y + things[0].y) * w + x + things[0].x;
                src[i] = x >= l && x < l + 12 ? 0xff777777u : mv_under[i / w][i % w];
                mv_kind[i / w][i % w] = x >= l && x < l + 12 ? 132 : 2;
            }
        motion.collect(src.data(), w, h, 0, 0, cont);
    };
    pose(0, false);
    walk(0, 3, 0);
    pose(2, true);
    assert(motion.items.size() == 1 && !motion.items[0].between.empty());
    int used = h + 2 * pad;
    assert(motion.pack(atlas.data(), pitch, pad, h, used, src.data(), w));
    motion.draw(nullptr, nullptr, 2, 0, 0, 1, 2);
    assert(in.w == 48);
    const auto* mid = &atlas[(in.y + 12) * pitch + in.x];
    assert(!mid[11] && mid[12] && mid[35] && !mid[36]);
    pose(2, true);
    assert(motion.items.empty());
    pose(0, true); // standing, only the legs
    assert(motion.items.size() == 1 && !motion.items[0].dx && !motion.items[0].between.empty());
#endif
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
    puts("Overlaps, crossings, trees, controls, fog, bars, crowds, arrivals and refusals passed.");
}
