// Held-picture lookahead for steady 30 Hz frames (LB-06).
// Pure C++20 with no SDL or guest access. Includer must #include <cstdint>
// first (no system headers here so this file can be included in a namespace).

inline bool lb_held_parity(uint32_t vblank, uint32_t pass_start, int mode) {
    const int32_t d = static_cast<int32_t>(vblank - pass_start);
    if (d < -3 || d > 4) return false;
    return ((d & 1) != 0) == (mode == 1);
}

struct HeldPicture {
    bool skip = false;
    bool last_held = false;
    bool show_next = false;

    // Asked when the picture's lines begin. The game counts the refresh only
    // after the picture has been shown, so the counter is still the same then.
    bool ahead(bool engaged, bool allowed, uint32_t vblank_now, uint32_t pass_start, int mode) {
        skip = engaged && allowed && mode != 0 && !last_held && !show_next &&
               lb_held_parity(vblank_now, pass_start, mode);
        return skip;
    }

    // What settle() is going to answer for this picture.
    bool will_hold(bool hold) const { return skip || (hold && !show_next); }

    bool settle(bool hold) {
        const bool held = will_hold(hold);
        show_next = skip && !hold;
        skip = false;
        last_held = held;
        return held;
    }
};
