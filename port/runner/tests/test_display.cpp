// Exercise the real desktop layout state machine using a deterministic SDL
// double. Count mode changes, not milliseconds or predicted audio dropouts.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

struct SDL_Window { unsigned flags = 0; int monitor = 0; };
struct SDL_Rect { int x, y, w, h; };
using SDL_GLContext = void*;
constexpr unsigned SDL_WINDOW_FULLSCREEN = 1, SDL_WINDOW_FULLSCREEN_DESKTOP = 0x1001;
constexpr unsigned SDL_WINDOW_MAXIMIZED = 2, SDL_WINDOW_MINIMIZED = 4;
constexpr int SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS = 0;
static int monitors = 2, enters = 0, leaves = 0, destroys = 0, moves = 0;
static bool mirror = false, fail_mode = false;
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
    w->flags = flags;
    return 0;
}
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

int main() {
    unsetenv("LB_LAYOUT");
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
    std::puts("Display transitions, swaps, fallback and mode failure passed.");
}
