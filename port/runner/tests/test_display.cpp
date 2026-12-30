// Exercise the real desktop layout state machine using a deterministic SDL
// double. Count mode changes, not milliseconds or predicted audio dropouts.
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

struct SDL_Window { unsigned flags = 0; int monitor = 0; };
struct SDL_Rect { int x, y, w, h; };
using SDL_GLContext = void*;
constexpr unsigned SDL_WINDOW_FULLSCREEN = 1, SDL_WINDOW_FULLSCREEN_DESKTOP = 0x1001;
constexpr unsigned SDL_WINDOW_MAXIMIZED = 2, SDL_WINDOW_MINIMIZED = 4;
constexpr int SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS = 0;
static int monitors = 2, enters = 0, leaves = 0, destroys = 0, moves = 0;
static bool mirror = false, fail_mode = false, fail_exit = false;
static unsigned long long ticks_ms = 0;
static struct { bool enhanced = true; } g_set;

SDL_Window* SDL_GL_GetCurrentWindow() { return nullptr; }
SDL_GLContext SDL_GL_GetCurrentContext() { return nullptr; }
void SDL_GL_MakeCurrent(SDL_Window*, SDL_GLContext) {}
int SDL_GetNumVideoDisplays() { return monitors; }
int SDL_GetWindowDisplayIndex(SDL_Window* w) { return w->monitor; }
int SDL_GetDisplayBounds(int i, SDL_Rect* r) {
    if (i < 0 || i >= monitors) return -1;
    *r = {mirror ? 0 : 1920 * i, 0, 1920, 1080};
    return 0;
}
bool SDL_HasIntersection(SDL_Rect* a, SDL_Rect* b) { return a->x == b->x; }
void SDL_SetHint(int, const char*) {}
unsigned SDL_GetWindowFlags(SDL_Window* w) { return w->flags; }
void SDL_RestoreWindow(SDL_Window* w) { w->flags &= ~(SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED); }
int SDL_WINDOWPOS_CENTERED_DISPLAY(int index) { return index; }
void SDL_SetWindowPosition(SDL_Window* w, int index, int) { ++moves; w->monitor = index; }
int SDL_SetWindowFullscreen(SDL_Window* w, unsigned flags) {
    if (flags) ++enters;
    else ++leaves;
    if (flags && fail_mode) return -1;
    if (!flags && fail_exit) return -1;
    w->flags = flags;
    return 0;
}
unsigned long long SDL_GetTicks64() { return ticks_ms; }
const char* SDL_GetError() { return "simulated failure"; }
std::string settings_path(const char* leaf) { return leaf; }
namespace ImGui {
void TextUnformatted(const char*) {}
bool RadioButton(const char*, bool) { return false; }
bool Button(const char*) { return false; }
void SameLine() {}
void BeginDisabled(bool) {}
void EndDisabled() {}
void TextDisabled(const char*) {}
void Separator() {}
}

#include "lb_display.inc"
static void top_own_destroy() { ++destroys; }

static void test_companion_cache() {
    static std::uint32_t frame[CompanionCache::kWidth * CompanionCache::kHeight]{};
    auto fill_frame = [&](std::uint32_t seed) {
        for (int i = 0; i < CompanionCache::kWidth * CompanionCache::kHeight; ++i) {
            frame[i] = seed ^ (static_cast<std::uint32_t>(i) * 2654435761u);
        }
    };
    constexpr int W = CompanionCache::kWidth;
    constexpr int H = CompanionCache::kHeight;
    const SDL_Rect zero_box{0, 0, 0, 0};
    const SDL_Rect box_a{12, 24, 48, 36};

    companion_cache.invalidate();
    fill_frame(0x11223344u);

    assert(!companion_cache.can_skip(false, frame, W, H, false, zero_box, 1000));
    companion_cache.commit(false, frame, W, H, false, zero_box, 1000);
    assert(!companion_cache.valid);
    assert(!companion_cache.can_skip(true, nullptr, W, H, false, zero_box, 1000));
    assert(!companion_cache.can_skip(true, frame, W - 1, H, false, zero_box, 1000));
    assert(!companion_cache.can_skip(true, frame, W, H - 1, false, zero_box, 1000));
    assert(!companion_cache.can_skip(true, frame, W, H, false, zero_box, 1000));

    companion_cache.commit(true, frame, W, H, false, zero_box, 1000);
    assert(companion_cache.valid);
    assert(companion_cache.can_skip(true, frame, W, H, false, zero_box, 1016));
    assert(companion_cache.can_skip(true, frame, W, H, false, SDL_Rect{9, 9, 9, 9}, 1032));

    reinterpret_cast<unsigned char*>(frame)[CompanionCache::kBytes - 1] ^= 0x01u;
    assert(!companion_cache.can_skip(true, frame, W, H, false, zero_box, 1048));
    companion_cache.commit(true, frame, W, H, false, zero_box, 1048);
    assert(companion_cache.can_skip(true, frame, W, H, false, zero_box, 1064));

    assert(!companion_cache.can_skip(true, frame, W, H, true, zero_box, 1080));
    companion_cache.commit(true, frame, W, H, true, zero_box, 1080);
    assert(companion_cache.can_skip(true, frame, W, H, true, zero_box, 1096));
    assert(!companion_cache.can_skip(true, frame, W, H, false, zero_box, 1112));

    assert(!companion_cache.can_skip(true, frame, W, H, true, box_a, 1128));
    companion_cache.commit(true, frame, W, H, true, box_a, 1128);
    assert(companion_cache.can_skip(true, frame, W, H, true, box_a, 1144));
    assert(!companion_cache.can_skip(true, frame, W, H, true, SDL_Rect{13, 24, 48, 36}, 1144));
    assert(!companion_cache.can_skip(true, frame, W, H, true, SDL_Rect{12, 25, 48, 36}, 1144));
    assert(!companion_cache.can_skip(true, frame, W, H, true, SDL_Rect{12, 24, 49, 36}, 1144));
    assert(!companion_cache.can_skip(true, frame, W, H, true, SDL_Rect{12, 24, 48, 37}, 1144));
    assert(!companion_cache.can_skip(true, frame, W, H, false, box_a, 1144));

    assert(companion_cache.can_skip(true, frame, W, H, true, box_a, 1128 + 249));
    assert(!companion_cache.can_skip(true, frame, W, H, true, box_a, 1128 + 250));
    assert(!companion_cache.can_skip(true, frame, W, H, true, box_a, 1127));
    companion_cache.commit(true, frame, W, H, true, box_a, 1128 + 250);
    assert(companion_cache.can_skip(true, frame, W, H, true, box_a, 1128 + 250 + 249));
    assert(!companion_cache.can_skip(true, frame, W, H, true, box_a, 1128 + 250 + 250));

    companion_cache.commit(true, frame, W, H, true, box_a, 2000);
    assert(companion_cache.can_skip(true, frame, W, H, true, box_a, 2016));
    companion_cache.invalidate();
    assert(!companion_cache.valid);
    assert(!companion_cache.can_skip(true, frame, W, H, true, box_a, 2016));

    companion_cache.commit(true, frame, W, H, true, box_a, 2100);
    assert(companion_cache.can_skip(true, frame, W, H, true, box_a, 2116));
    assert(!companion_cache.can_skip(false, frame, W, H, true, box_a, 2132));
    assert(!companion_cache.valid);
    assert(!companion_cache.can_skip(true, frame, W, H, true, box_a, 2148));

    companion_cache.commit(true, frame, W, H, true, box_a, 2200);
    assert(!companion_cache.can_skip(true, frame, 128, 96, true, box_a, 2216));
    assert(!companion_cache.valid);
    assert(!companion_cache.can_skip(true, frame, W, H, true, box_a, 2232));

    companion_cache.invalidate();
    int submissions = 0;
    for (int tick = 0; tick < 60; ++tick) {
        const int pic = tick / 4;
        const unsigned long long now_ms = 10000ull + (static_cast<unsigned long long>(tick) * 1000ull) / 60ull;
        fill_frame(0x55000000u + static_cast<std::uint32_t>(pic));
        if (!companion_cache.can_skip(true, frame, W, H, true, box_a, now_ms)) {
            ++submissions;
            companion_cache.commit(true, frame, W, H, true, box_a, now_ms);
        }
    }
    assert(submissions == 15);
}

static void test_wheel_zoom_direction() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float tiny = std::numeric_limits<float>::min();

    // Offline: positive and negative integer + precise deltas.
    assert(wheel_zoom_direction(1, 1.0f, true) == 1);
    assert(wheel_zoom_direction(3, 2.5f, true) == 1);
    assert(wheel_zoom_direction(-1, -1.0f, true) == -1);
    assert(wheel_zoom_direction(-3, -2.5f, true) == -1);

    // Offline: fractional preciseY with zero integer tick.
    assert(wheel_zoom_direction(0, 0.25f, true) == 1);
    assert(wheel_zoom_direction(0, -0.25f, true) == -1);
    assert(wheel_zoom_direction(0, 0.001f, true) == 1);
    assert(wheel_zoom_direction(0, -0.001f, true) == -1);
    assert(wheel_zoom_direction(0, tiny, true) == 1);
    assert(wheel_zoom_direction(0, -tiny, true) == -1);

    // Offline: contradictory integer y uses sign of finite nonzero preciseY.
    assert(wheel_zoom_direction(1, -0.5f, true) == -1);
    assert(wheel_zoom_direction(-1, 0.5f, true) == 1);
    assert(wheel_zoom_direction(480, -0.1f, true) == -1);
    assert(wheel_zoom_direction(-480, 0.1f, true) == 1);

    // Offline: zero preciseY falls back to integer y, or 0 if both are zero.
    assert(wheel_zoom_direction(0, 0.0f, true) == 0);
    assert(wheel_zoom_direction(0, -0.0f, true) == 0);
    assert(wheel_zoom_direction(1, 0.0f, true) == 1);
    assert(wheel_zoom_direction(-1, 0.0f, true) == -1);
    assert(wheel_zoom_direction(2, -0.0f, true) == 1);
    assert(wheel_zoom_direction(-2, -0.0f, true) == -1);

    // Offline: nonfinite preciseY falls back to integer y, or 0 if y is zero.
    assert(wheel_zoom_direction(0, nan, true) == 0);
    assert(wheel_zoom_direction(0, -nan, true) == 0);
    assert(wheel_zoom_direction(0, inf, true) == 0);
    assert(wheel_zoom_direction(0, -inf, true) == 0);
    assert(wheel_zoom_direction(1, nan, true) == 1);
    assert(wheel_zoom_direction(-1, nan, true) == -1);
    assert(wheel_zoom_direction(1, inf, true) == 1);
    assert(wheel_zoom_direction(1, -inf, true) == 1);
    assert(wheel_zoom_direction(-1, inf, true) == -1);
    assert(wheel_zoom_direction(-1, -inf, true) == -1);

    // Network and replay (offline == false): integer y only.
    assert(wheel_zoom_direction(1, 1.0f, false) == 1);
    assert(wheel_zoom_direction(-1, -1.0f, false) == -1);
    assert(wheel_zoom_direction(0, 0.25f, false) == 0);
    assert(wheel_zoom_direction(0, -0.25f, false) == 0);
    assert(wheel_zoom_direction(0, 1.0f, false) == 0);
    assert(wheel_zoom_direction(0, -1.0f, false) == 0);
    assert(wheel_zoom_direction(1, -2.0f, false) == 1);
    assert(wheel_zoom_direction(-1, 2.0f, false) == -1);
    assert(wheel_zoom_direction(0, 0.0f, false) == 0);
    assert(wheel_zoom_direction(0, -0.0f, false) == 0);
    assert(wheel_zoom_direction(1, 0.0f, false) == 1);
    assert(wheel_zoom_direction(-1, -0.0f, false) == -1);
    assert(wheel_zoom_direction(0, nan, false) == 0);
    assert(wheel_zoom_direction(0, inf, false) == 0);
    assert(wheel_zoom_direction(0, -inf, false) == 0);
    assert(wheel_zoom_direction(1, nan, false) == 1);
    assert(wheel_zoom_direction(-1, nan, false) == -1);
    assert(wheel_zoom_direction(1, -inf, false) == 1);
    assert(wheel_zoom_direction(-1, inf, false) == -1);
}

static void test_steady_controls() {
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    assert(near(steady_control_scale(1.0f, 1.5f, 1440, true), 2.0f));
    assert(near(steady_control_scale(1.0f, 3.0f, 1440, true), 1.0f));

    const float steady_shown[] = {1.0f, 1.25f, 1.5f, 2.0f, 2.5f};
    for (float shown : steady_shown) {
        const float s = steady_control_scale(1.0f, shown, 1440, true);
        assert(near(shown * s, 3.0f));
    }

    assert(near(steady_control_scale(1.0f, 4.0f, 1440, true), 1.0f));
    assert(steady_control_scale(1.0f, 10.0f, 1440, true) >= 1.0f);
    assert(near(steady_control_scale(1.0f, 10.0f, 1440, true), 1.0f));

    assert(near(steady_control_scale(1.5f, 1.5f, 1440, true), 3.0f));

    const float off_shown[] = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
    for (float shown : off_shown) {
        assert(near(steady_control_scale(1.0f, shown, 1440, false), 1.0f));
        assert(near(steady_control_scale(1.75f, shown, 1440, false), 1.75f));
    }

    assert(near(steady_control_scale(1.5f, 0.0f, 1440, true), 1.5f));
    assert(near(steady_control_scale(1.5f, -1.0f, 1440, true), 1.5f));
    assert(near(steady_control_scale(1.5f, nan, 1440, true), 1.5f));
    assert(near(steady_control_scale(1.5f, inf, 1440, true), 1.5f));
    assert(near(steady_control_scale(1.5f, 1.5f, 0, true), 1.5f));
    assert(near(steady_control_scale(1.5f, 1.5f, -480, true), 1.5f));
    assert(near(steady_control_scale(0.5f, 1.5f, 1440, true), 2.0f));
    assert(near(steady_control_scale(nan, 1.5f, 1440, true), 2.0f));
    assert(near(steady_control_scale(0.5f, 1.5f, 1440, false), 1.0f));
    assert(near(steady_control_scale(nan, 0.0f, 0, true), 1.0f));

    assert(near(steady_control_scale(1.0f, 0.25f, 1440, true), 6.0f));
    assert(near(steady_control_scale(3.0f, 1.0f, 1440, true), 6.0f));
    assert(near(steady_control_scale(1.0f, std::numeric_limits<float>::min(), 1440, true), 6.0f));
}

static void test_change_waits_for_sound() {
    monitors = 2;
    mirror = false;
    fail_mode = false;
    fail_exit = false;
    g_set.enhanced = true;
    ticks_ms = 1000;

    SDL_Window w;
    desktop_layout = DesktopLayout::Window;
    main_monitor = 0;
    other_monitor = 1;
    dual_active = false;
    display_dirty = false;
    display_write = false;
    display_buffered = false;
    display_ready = false;
    display_first = false;
    display_since = 0;

    // Before the frontend asks, a change is applied at once.
    int before_enters = enters, before_leaves = leaves, before_moves = moves, before_destroys = destroys;
    request_layout(DesktopLayout::Full);
    display_tick(&w);
    assert(enters == before_enters + 1 && leaves == before_leaves && moves == before_moves + 1);
    assert(w.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && !display_dirty);

    // The very first layout is applied at once even if the frontend asked before.
    SDL_Window first_win;
    desktop_layout = DesktopLayout::Full;
    main_monitor = 0;
    other_monitor = -1;
    dual_active = false;
    display_dirty = true;
    display_write = false;
    display_buffered = false;
    display_ready = false;
    display_first = true;
    display_since = 0;
    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    assert(lb_display_change_waits() == 0);
    assert(display_buffered);
    display_tick(&first_win);
    assert(enters == before_enters + 1 && leaves == before_leaves && moves == before_moves + 1 && destroys == before_destroys + 1);
    assert(first_win.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && !display_dirty && !display_first);
    assert(lb_display_change_waits() == 0);

    // After lb_display_change_waits() was called, a change waits until lb_display_change_ready().
    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    ticks_ms = 2000;
    request_layout(DesktopLayout::Window);
    assert(lb_display_change_waits() == 1);
    display_tick(&first_win);
    assert(enters == before_enters && leaves == before_leaves && moves == before_moves && destroys == before_destroys);
    assert(first_win.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && display_dirty);
    assert(lb_display_change_waits() == 1);

    lb_display_change_ready();
    assert(lb_display_change_waits() == 0);
    display_tick(&first_win);
    assert(enters == before_enters && leaves == before_leaves + 1 && moves == before_moves && destroys == before_destroys);
    assert(first_win.flags == 0 && !display_dirty);
    assert(lb_display_change_waits() == 0);

    // After a change the next one waits again, until 800 ms have passed (check at 799 and 800).
    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    ticks_ms = 5000;
    request_layout(DesktopLayout::Dual);
    assert(lb_display_change_waits() == 1);
    display_tick(&first_win);
    assert(enters == before_enters && leaves == before_leaves && moves == before_moves && destroys == before_destroys);
    assert(first_win.flags == 0 && !dual_active && display_dirty);

    ticks_ms = 5799;
    display_tick(&first_win);
    assert(enters == before_enters && leaves == before_leaves && moves == before_moves && destroys == before_destroys);
    assert(first_win.flags == 0 && !dual_active && display_dirty);
    assert(lb_display_change_waits() == 1);

    ticks_ms = 5800;
    display_tick(&first_win);
    assert(enters == before_enters + 1 && leaves == before_leaves && moves == before_moves + 1 && destroys == before_destroys + 1);
    assert(first_win.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && dual_active && first_win.monitor == 0 && !display_dirty);
    assert(lb_display_change_waits() == 0);

    // Two swaps requested before the change end on the original monitor.
    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    ticks_ms = 7000;
    request_layout(DesktopLayout::Dual, true);
    assert(main_monitor == 1 && other_monitor == 0);
    assert(lb_display_change_waits() == 1);
    display_tick(&first_win);
    assert(enters == before_enters && leaves == before_leaves && moves == before_moves && destroys == before_destroys);
    assert(first_win.monitor == 0 && display_dirty);

    request_layout(DesktopLayout::Dual, true);
    assert(main_monitor == 0 && other_monitor == 1);
    assert(lb_display_change_waits() == 1);
    lb_display_change_ready();
    display_tick(&first_win);
    assert(first_win.monitor == 0 && main_monitor == 0 && other_monitor == 1 && dual_active && !display_dirty);
    assert(enters == before_enters && leaves == before_leaves && moves == before_moves && destroys == before_destroys + 1);
    assert(lb_display_change_waits() == 0);

    display_buffered = false;
    display_ready = false;
    display_first = false;
    display_since = 0;
}

int main() {
    unsetenv("LB_LAYOUT");
    unsetenv("LB_DISPLAY_PREFILL");
    SDL_Window main;
    display_tick(&main);
    desktop_controls();
    auto change = [&](DesktopLayout mode, bool swap = false) {
        request_layout(mode, swap);
        display_tick(&main);
    };
    change(DesktopLayout::Full);
    assert(enters == 1 && !dual_active);
    for (int i = 0; i < 20; ++i) {
        change(DesktopLayout::Dual);
        assert(dual_active && main.monitor == 0);
        int before = destroys;
        change(DesktopLayout::Dual);
        assert(before == destroys);
        change(DesktopLayout::Full);
        assert(!dual_active);
    }
    change(DesktopLayout::Dual);
    g_set.enhanced = false;
    display_tick(&main);
    assert(!dual_active);
    g_set.enhanced = true;
    display_tick(&main);
    assert(dual_active && enters == 1 && leaves == 0 && moves == 1);
    change(DesktopLayout::Dual, true);
    assert(main.monitor == 1 && enters == 2 && leaves == 1 && moves == 2);
    monitors = 1;
    display_dirty = true;
    display_tick(&main);
    assert(main.monitor == 0 && !dual_active && enters == 3 && leaves == 2);
    monitors = 2;
    mirror = true;
    display_dirty = true;
    display_tick(&main);
    assert(!dual_active && enters == 3 && leaves == 2);
    change(DesktopLayout::Window);
    assert(main.flags == 0 && leaves == 3);
    fail_mode = true;
    change(DesktopLayout::Full);
    assert(desktop_layout == DesktopLayout::Window && !dual_active);
    test_companion_cache();
    test_wheel_zoom_direction();
    test_steady_controls();
    auto check_cfg = [&](DesktopLayout expected_mode, int expected_screen) {
        int mode = -1, screen = -1;
        FILE* f = std::fopen(settings_path("display.cfg").c_str(), "r");
        assert(f != nullptr);
        const int got = std::fscanf(f, "%d %d", &mode, &screen);
        std::fclose(f);
        assert(got == 2 && mode == static_cast<int>(expected_mode) && screen == expected_screen);
    };
    fail_mode = false;
    mirror = false;
    g_set.enhanced = true;
    monitors = 2;

    // Failed fullscreen exit on a windowed request from single fullscreen.
    change(DesktopLayout::Full);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    check_cfg(DesktopLayout::Full, 0);

    int before_enters = enters, before_leaves = leaves, before_moves = moves, before_destroys = destroys;
    fail_exit = true;
    change(DesktopLayout::Window);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    assert(!display_dirty && !display_write);
    check_cfg(DesktopLayout::Full, 0);

    display_tick(&main);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    check_cfg(DesktopLayout::Full, 0);

    fail_exit = false;
    change(DesktopLayout::Window);
    assert(leaves == before_leaves + 2 && enters == before_enters && moves == before_moves && destroys == before_destroys);
    assert(main.flags == 0 && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Window && !dual_active);
    check_cfg(DesktopLayout::Window, 0);

    // Failed fullscreen exit on a windowed request from dual fullscreen.
    change(DesktopLayout::Dual);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Dual && dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    check_cfg(DesktopLayout::Dual, 0);

    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    fail_exit = true;
    change(DesktopLayout::Window);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys + 1);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    assert(!display_dirty && !display_write);
    check_cfg(DesktopLayout::Dual, 0);

    display_tick(&main);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys + 1);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    check_cfg(DesktopLayout::Dual, 0);

    fail_exit = false;
    change(DesktopLayout::Window);
    assert(leaves == before_leaves + 2 && enters == before_enters && moves == before_moves && destroys == before_destroys + 1);
    assert(main.flags == 0 && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Window && !dual_active);
    check_cfg(DesktopLayout::Window, 0);

    // Failed fullscreen exit on a monitor swap from dual fullscreen.
    change(DesktopLayout::Dual);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Dual && dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    check_cfg(DesktopLayout::Dual, 0);

    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    fail_exit = true;
    change(DesktopLayout::Dual, true);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys + 1);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    assert(!display_dirty && !display_write);
    check_cfg(DesktopLayout::Dual, 0);

    display_tick(&main);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys + 1);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 0);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    check_cfg(DesktopLayout::Dual, 0);

    fail_exit = false;
    change(DesktopLayout::Dual, true);
    assert(leaves == before_leaves + 2 && enters == before_enters + 1 && moves == before_moves + 1 && destroys == before_destroys + 2);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 1);
    assert(desktop_layout == DesktopLayout::Dual && dual_active);
    assert(main_monitor == 1 && other_monitor == 0);
    check_cfg(DesktopLayout::Dual, 1);

    // Failed swap from monitor 1 preserves actual monitor 1 without persisting.
    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    fail_exit = true;
    change(DesktopLayout::Dual, true);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys + 1);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 1);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    assert(main_monitor == 1 && other_monitor == 0);
    assert(!display_dirty && !display_write);
    check_cfg(DesktopLayout::Dual, 1);

    // Failed exit when the window's display index is out of range keeps main_monitor valid.
    before_enters = enters;
    before_leaves = leaves;
    before_moves = moves;
    before_destroys = destroys;
    monitors = 1;
    change(DesktopLayout::Window);
    assert(leaves == before_leaves + 1 && enters == before_enters && moves == before_moves && destroys == before_destroys);
    assert(main.flags == SDL_WINDOW_FULLSCREEN_DESKTOP && main.monitor == 1);
    assert(desktop_layout == DesktopLayout::Full && !dual_active);
    assert(main_monitor == 0 && other_monitor == -1);
    assert(!display_dirty && !display_write);
    check_cfg(DesktopLayout::Dual, 1);

    monitors = 2;
    fail_exit = false;
    change(DesktopLayout::Window);
    assert(leaves == before_leaves + 2 && enters == before_enters && moves == before_moves && destroys == before_destroys);
    assert(main.flags == 0);
    assert(desktop_layout == DesktopLayout::Window && !dual_active);
    assert(main_monitor == 0 && other_monitor == 1);
    check_cfg(DesktopLayout::Window, 0);
    test_change_waits_for_sound();
    std::puts("Display transitions, swaps, fallback and mode failure passed.");
}
