// Included by lb_overlay.cpp after the top-window state. Apply mode changes
// on the next draw, outside event dispatch and before either window renders.
static inline int wheel_zoom_direction(int y, float precise_y, bool offline) {
    if (offline && std::isfinite(precise_y) && precise_y != 0.0f)
        return precise_y > 0.0f ? 1 : -1;
    if (y > 0) return 1;
    if (y < 0) return -1;
    return 0;
}

// Opposite of the magnification so controls stay steady on screen,
// never smaller than the original because lb_hud.cpp only enlarges.
static inline float steady_control_scale(float chosen, float shown, int window_h, bool steady) {
    if (!std::isfinite(chosen) || chosen < 1.0f) chosen = 1.0f;
    if (!steady || !std::isfinite(shown) || shown <= 0.0f || window_h <= 0) return chosen;
    const float wanted = chosen * static_cast<float>(window_h) / 480.0f;
    const float result = wanted / shown;
    if (!(result >= 1.0f)) return 1.0f;
    if (result > 6.0f) return 6.0f;
    return result;
}

enum class DesktopLayout { Window, Full, Dual };
static DesktopLayout desktop_layout = DesktopLayout::Window;
static int main_monitor = 0, other_monitor = -1;
static bool display_dirty = true, display_write = false;
static bool dual_active = false;
static bool display_buffered = false, display_ready = false, display_first = true;
static unsigned long long display_since = 0;
constexpr unsigned long long kDisplayWaitMs = 800;

static bool display_must_wait() {
    if (display_first || !display_buffered || display_ready) return false;
    const unsigned long long now = SDL_GetTicks64();
    if (!display_since) display_since = now ? now : 1;
    return now < display_since || (now - display_since) < kDisplayWaitMs;
}

extern "C" int lb_display_change_waits(void) {
    static const bool off = [] {
        const char* v = std::getenv("LB_DISPLAY_PREFILL");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (off) return 0;
    display_buffered = true;
    return (display_dirty && !display_first && !display_ready) ? 1 : 0;
}

extern "C" void lb_display_change_ready(void) {
    display_ready = true;
}

static void top_own_destroy();

struct CompanionCache {
    static constexpr int kWidth = 256;
    static constexpr int kHeight = 192;
    static constexpr unsigned kBytes = 256u * 192u * 4u;
    static constexpr unsigned long long kRefreshMs = 250ull;

    bool valid = false;
    bool has_box = false;
    SDL_Rect box{0, 0, 0, 0};
    unsigned long long last_ms = 0;
    unsigned char pixels[kBytes]{};

    void invalidate() { valid = false; }

    static bool eligible(bool dual, const void* src, int w, int h) {
        return dual && src != nullptr && w == kWidth && h == kHeight;
    }

    static bool same_box(bool a_has, const SDL_Rect& a, bool b_has, const SDL_Rect& b) {
        if (a_has != b_has) return false;
        if (!a_has) return true;
        return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
    }

    bool can_skip(bool dual, const void* src, int w, int h,
                  bool box_present, const SDL_Rect& box_rect,
                  unsigned long long now_ms) {
        if (!eligible(dual, src, w, h)) {
            invalidate();
            return false;
        }
        if (!valid) return false;
        if (now_ms < last_ms || (now_ms - last_ms) >= kRefreshMs) return false;
        if (!same_box(has_box, box, box_present, box_rect)) return false;
        return std::memcmp(pixels, src, kBytes) == 0;
    }

    void commit(bool dual, const void* src, int w, int h,
                bool box_present, const SDL_Rect& box_rect,
                unsigned long long now_ms) {
        if (!eligible(dual, src, w, h)) {
            invalidate();
            return;
        }
        std::memcpy(pixels, src, kBytes);
        has_box = box_present;
        box = box_present ? box_rect : SDL_Rect{0, 0, 0, 0};
        last_ms = now_ms;
        valid = true;
    }
};

static CompanionCache companion_cache;

// A second accelerated renderer may select its own GL context. Return to
// the frontend's context even when texture creation or fullscreen fails.
struct RestoreDesktopGL {
    SDL_Window* window = SDL_GL_GetCurrentWindow();
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    ~RestoreDesktopGL() {
        if (window && context && SDL_GL_GetCurrentContext() != context)
            SDL_GL_MakeCurrent(window, context);
    }
};

static int select_other(int primary) {
    SDL_Rect main{}, other{};
    if (SDL_GetDisplayBounds(primary, &main) != 0) return -1;
    const int n = SDL_GetNumVideoDisplays();
    for (int i = 0; i < n; ++i) {
        if (i != primary && SDL_GetDisplayBounds(i, &other) == 0 &&
            !SDL_HasIntersection(&main, &other)) return i;
    }
    return -1;
}

static void request_layout(DesktopLayout which, bool swap = false) {
    if (!swap && !display_dirty && desktop_layout == which) return;
    if (swap && other_monitor >= 0) {
        int keep = main_monitor;
        main_monitor = other_monitor;
        other_monitor = keep;
    }
    desktop_layout = which;
    display_dirty = display_write = true;
}

static bool make_full(SDL_Window* window, int display) {
    if (SDL_GetWindowFlags(window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED))
        SDL_RestoreWindow(window);
    const int center = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
    SDL_SetWindowPosition(window, center, center);
    if (SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP) == 0) return true;
    std::fprintf(stderr, "[lb_display] fullscreen failed: %s\n", SDL_GetError());
    return false;
}

static void display_tick(SDL_Window* window) {
    static bool initialized = false;
    static bool enhanced = false;
    if (!initialized) {
        initialized = true;
        SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
        if (FILE* f = std::fopen(settings_path("display.cfg").c_str(), "r")) {
            int mode = 0, screen = 0;
            if (std::fscanf(f, "%d %d", &mode, &screen) == 2 && mode >= 0 && mode <= 2) {
                desktop_layout = static_cast<DesktopLayout>(mode);
                main_monitor = screen;
            }
            std::fclose(f);
        }
        // The environment overrides the initial layout for this session only.
        if (const char* v = std::getenv("LB_LAYOUT")) {
            if (!std::strcmp(v, "dual")) desktop_layout = DesktopLayout::Dual;
            if (!std::strcmp(v, "full")) desktop_layout = DesktopLayout::Full;
            if (!std::strcmp(v, "window")) desktop_layout = DesktopLayout::Window;
        }
    }
    // A missing second display or DS Vanilla temporarily uses single fullscreen.
    if (enhanced != g_set.enhanced && desktop_layout == DesktopLayout::Dual) display_dirty = true;
    enhanced = g_set.enhanced;
    if (display_dirty && display_must_wait()) return;
    if (!display_dirty) return;
    display_dirty = false;
    display_first = false;
    display_ready = false;
    display_since = 0;
    companion_cache.invalidate();
    const int displays = SDL_GetNumVideoDisplays();
    if (main_monitor < 0 || main_monitor >= displays) main_monitor = 0;
    other_monitor = select_other(main_monitor);
    if (dual_active || desktop_layout != DesktopLayout::Window) top_own_destroy();
    // Full and dual use the same main desktop window. A mode reset here
    // can block the audio producer for two compositor transitions.
    const auto flags = SDL_GetWindowFlags(window);
    const bool fullscreen = desktop_layout != DesktopLayout::Window;
    const bool keep_main = fullscreen &&
        (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP &&
        !(flags & SDL_WINDOW_MINIMIZED) && SDL_GetWindowDisplayIndex(window) == main_monitor;
    if (!keep_main) {
        if ((flags & SDL_WINDOW_FULLSCREEN) && SDL_SetWindowFullscreen(window, 0) != 0) {
            std::fprintf(stderr, "[lb_display] fullscreen exit failed: %s\n", SDL_GetError());
            const int current = SDL_GetWindowDisplayIndex(window);
            if (current >= 0 && current < displays) main_monitor = current;
            other_monitor = select_other(main_monitor);
            desktop_layout = DesktopLayout::Full;
            display_write = false;
        } else if (fullscreen && !make_full(window, main_monitor)) {
            desktop_layout = DesktopLayout::Window;
        }
    }
    dual_active = desktop_layout == DesktopLayout::Dual && other_monitor >= 0 && enhanced;
    if (display_write) {
        display_write = false;
        const std::string path = settings_path("display.cfg");
        const std::string temp = path + ".tmp";
        if (FILE* f = std::fopen(temp.c_str(), "w")) {
            const bool ok = std::fprintf(f, "%d %d\n", (int)desktop_layout, main_monitor) > 0;
            if (std::fclose(f) == 0 && ok) std::rename(temp.c_str(), path.c_str());
        }
    }
}

static void desktop_controls() {
    ImGui::TextUnformatted("Display mode");
    if (ImGui::RadioButton("Windowed", desktop_layout == DesktopLayout::Window))
        request_layout(DesktopLayout::Window);
    ImGui::SameLine();
    if (ImGui::RadioButton("Fullscreen (F11)", desktop_layout != DesktopLayout::Window && !dual_active))
        request_layout(DesktopLayout::Full);
    const bool can_split = other_monitor >= 0 && g_set.enhanced;
    ImGui::BeginDisabled(!can_split);
    if (ImGui::RadioButton("Dual fullscreen (F10)", dual_active)) request_layout(DesktopLayout::Dual);
    ImGui::SameLine();
    if (ImGui::Button("Swap monitors (Shift+F10)")) request_layout(DesktopLayout::Dual, true);
    ImGui::EndDisabled();
    if (!can_split) ImGui::TextDisabled("Dual fullscreen needs Enhanced mode and two separate displays.");
    ImGui::Separator();
}
