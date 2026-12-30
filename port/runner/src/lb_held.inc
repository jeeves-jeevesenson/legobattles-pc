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

    bool ahead(bool engaged, bool allowed, uint32_t vblank_now, uint32_t pass_start, int mode) {
        skip = engaged && allowed && mode != 0 && !last_held && !show_next &&
               lb_held_parity(vblank_now + 1u, pass_start, mode);
        return skip;
    }

    bool settle(bool hold) {
        if (skip) {
            skip = false;
            show_next = !hold;
            last_held = true;
            return true;
        }
        if (show_next) {
            show_next = false;
            hold = false;
        }
        last_held = hold;
        return hold;
    }
};
