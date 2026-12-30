// Motion is based exclusively on consecutive, visible, rendered poses.
// Discard history when there is no stable field or the camera has cut.
extern "C" uint8_t mv_kind[1024][2048];
extern "C" uint32_t mv_under[1024][2048];
extern "C" int motion_units(int*, int);
extern "C" int mv_enabled();
extern "C" int mv_fast();
extern "C" int mv_poses();
#include "lb_phase.inc"
static unsigned moving_count = 0;
extern "C" unsigned mv_count() { return moving_count; }

struct MotionLayers {
    struct Body {
        int id, x, y, w, h, stamp, area;
        // Pieces of the last *displayed* field. Only used to check identity
        // and appearance where both frames are clear.
        std::vector<uint32_t> visible;
    };
    Body seen[256]{};
    struct Piece {
        int id, x, y, w, h, dx, dy;
        int sx = 0, sy = 0;
        bool bar = false;
        std::vector<uint32_t> between;
    };
    std::vector<Piece> items;
    int tick = 0, travel = 0;
    bool log = std::getenv("LB_MOTION_TRACE") != nullptr;

    void reset() {
        ++tick;
        items.clear();
        travel = 0;
        moving_count = 0;
    }
    void collect(const uint32_t* src, int w, int h, int left, int top, bool continuous) {
        reset();
        if (!mv_enabled())
            return;
        int info[256 * 7];
        const int n = motion_units(info, 256);
        for (int i = 0; i < n; ++i) {
            const int* r = info + i * 7;
            const int id = r[0], x = r[3] - left, y = r[4] - top, sw = r[5] - r[3],
                      sh = r[6] - r[4];
            // Small ground sprites only. Never reconstruct a partially
            // hidden character, cut through the HUD, or paint into fog.
            if (sw < 12 || sh < 12 || sw > 48 || sh > 48 || x < 9 || y < 20 || x + sw + 9 >= w ||
                y + sh + 9 >= h)
                continue;
            Body& last = seen[id & 255];
            int u = r[3] - last.x, v = r[4] - last.y;
            const int distance = std::max(abs(u), abs(v));
            const bool pair = continuous && last.stamp == tick - 1 && last.id == id &&
                              sw == last.w && sh == last.h && distance <= 7;
            // The selected unit's health display occupies 22 columns and
            // one or two four-row bars just above its draw rectangle.
            int by = 0;
            if (sw == 24) {
                for (int b : {10, 6}) {
                    bool full = true;
                    for (int j = -b; j < -2 && full; ++j)
                        for (int k = 0; k < 22; ++k)
                            if (mv_kind[y + j][x + k] != 132) {
                                full = false;
                                break;
                            }
                    if (full) {
                        by = b;
                        break;
                    }
                }
            }
            const int start = y - by;
            const int rh = sh + by;
            bool safe = true;
            // A billboard intersection could yield valid opaque pixels
            // from a different unit, even when the outside edges are clear.
            for (int a = 0; a < n; ++a) {
                if (a == i)
                    continue;
                const int* other = info + 7 * a;
                if (x < other[5] - left && x + sw > other[3] - left && start < other[6] - top &&
                    y + sh > other[4] - top) {
                    safe = false;
                    break;
                }
            }
            if (!safe)
                continue;
            // A partially obscured selected bar is ambiguous.
            if (sw == 24 && by < 10) {
                const int stop = by ? -by : -2;
                for (int j = -10; j < stop && safe; ++j)
                    for (int k = 0; k < 22; ++k)
                        if (mv_kind[y + j][x + k] == 132) {
                            safe = false;
                            break;
                        }
            }
            int area = 0, match = 0, common = 0;
            const bool compare = pair && int(last.visible.size()) == rh * sw;
            for (int j = start; j < y + sh && safe; ++j) {
                for (int k = x; k < x + sw; ++k) {
                    auto m = mv_kind[j][k];
                    if ((m != 2 && m != 132) || qol_ui[j][k]) {
                        safe = false;
                        break;
                    }
                    if (m != 132)
                        continue;
                    // Connected to a neighboring unit or a tree at the edge?
                    if ((k == x && mv_kind[j][k - 1] == 132) ||
                        (k == x + sw - 1 && mv_kind[j][k + 1] == 132) ||
                        (j == start && mv_kind[j - 1][k] == 132) ||
                        (j == y + sh - 1 && mv_kind[j + 1][k] == 132)) {
                        safe = false;
                        break;
                    }
                    if (j < y)
                        continue;
                    ++area;
                    if (compare) {
                        auto old = last.visible[(j - start) * sw + k - x];
                        common += old != 0;
                        match += old && old == (src[j * w + k] | 0xff000000u);
                    }
                }
            }
            if (!safe || area < 20 || area >= sw * sh * 95 / 100)
                continue;
            bool compatible = compare && common * 100 > area * 52 && match * 100 > area * 18;
            bool move = compatible && distance;
            bool phase = compatible && mv_poses() && match < area - 3 &&
                         common * 100 >= area * 75 && match * 100 >= area * 38;
            if (compatible && !distance && !phase && match == area && area == last.area) {
                last.stamp = tick;
                continue;
            }
            if (move) {
                // The swept rectangle must be clean, including the health
                // bar. A newly entered obstacle always wins over smoothing.
                for (int j = start - std::max(0, v); j < y + sh - std::min(0, v) && move; ++j)
                    for (int k = x - std::max(0, u); k < x + sw - std::min(0, u); ++k) {
                        if (k >= x && k < x + sw && j >= start && j < y + sh)
                            continue;
                        if (mv_kind[j][k] != 2 || qol_ui[j][k]) {
                            move = false;
                            break;
                        }
                    }
                for (auto& other : items)
                    if (x < other.x + other.w && x + sw > other.x && start < other.y + other.h &&
                        y + sh > other.y)
                        move = false;
            }
            uint32_t field[48 * 58];
            for (int j = 0; j < rh; ++j)
                for (int k = 0; k < sw; ++k)
                    field[j * sw + k] = mv_kind[start + j][x + k] == 132
                                            ? (src[(start + j) * w + x + k] | 0xff000000u)
                                            : 0;
            if ((move || (phase && !distance)) && items.size() < 64) {
                Piece p{id, x, start, sw, rh, u, v, 0, 0, by != 0, {}};
                if (phase && phase_between(last.visible.data(), field, sw, rh, by, p.between) &&
                    log)
                    std::fprintf(stderr, "[pose] id=%d tick=%d travel=%d\n", id, tick, distance);
                if (move || !p.between.empty()) {
                    items.emplace_back(std::move(p));
                    travel = std::max(travel, distance);
                }
            }
            if (log && pair && distance)
                std::fprintf(stderr,
                             "[unit-motion] %d at=%d,%d step=%d,%d area=%d common=%d same=%d "
                             "bar=%d accepted=%d\n",
                             id, x, y, u, v, area, common, match, by, int(move));
            last.id = id;
            last.x = r[3];
            last.y = r[4];
            last.w = sw;
            last.h = sh;
            last.stamp = tick;
            last.area = area;
            last.visible.assign(field, field + sw * rh);
        }
    }
    // Pack small cutouts in spare texture rows and restore exact terrain.
    // The working texture is private to the renderer, never the guest.
    bool pack(uint32_t* pixels, int pitch, int pad, int h, int& used, const uint32_t* src, int w) {
        int sx = 0, base = used, tall = 0;
        for (auto& unit : items) {
            const int span = unit.between.empty() ? unit.w : 3 * unit.w;
            if (sx + span > pitch) {
                base += tall;
                tall = sx = 0;
            }
            if (base + unit.h > 2 * h + 2 * pad)
                return false;
            unit.sx = sx;
            unit.sy = base;
            for (int j = 0; j < unit.h; ++j) {
                auto* strip = pixels + (base + j) * pitch + sx;
                if (!unit.between.empty())
                    std::memcpy(strip + unit.w, unit.between.data() + j * unit.w * 2,
                                unit.w * 2 * sizeof(*strip));
                auto* world = pixels + (unit.y + j + pad) * pitch + unit.x + pad;
                for (int i = 0; i < unit.w; ++i) {
                    int x = unit.x + i, y = unit.y + j;
                    if (mv_kind[y][x] == 132) {
                        strip[i] = src[y * w + x] | 0xff000000u;
                        world[i] = mv_under[y][x] | 0xff000000u;
                    } else
                        strip[i] = 0;
                }
            }
            tall = std::max(tall, unit.h);
            sx += span;
        }
        used = base + tall;
        return true;
    }
    int draw(SDL_Renderer* ren, SDL_Texture* atlas, int k, int sx, int sy, int pos, int steps) {
        int err = 0;
        for (auto& p : items) {
            int mx = std::lround(p.dx * k * double(steps - pos) / steps);
            int my = std::lround(p.dy * k * double(steps - pos) / steps);
            SDL_Rect from{p.sx, p.sy, p.w, p.h};
            if (!p.between.empty() && pos * 2 <= steps) {
                from.x += p.w;
                from.w *= 2;
                if (log)
                    std::fprintf(stderr, "[pose-blit] id=%d %d/%d\n", p.id, pos, steps);
            }
            SDL_Rect to{p.x * k + sx - mx, p.y * k + sy - my, p.w * k, p.h * k};
            err |= SDL_RenderCopy(ren, atlas, &from, &to);
            if (log)
                std::fprintf(stderr, "[unit-step] %d %d/%d %d,%d offset=%d,%d k=%d bar=%d\n", p.id,
                             pos, steps, to.x, to.y, mx, my, k, int(p.bar));
        }
        return err;
    }
};
struct DisplayCadence {
    int rate = 0, steps = 2, gap = 1, phase = 0;
    void screen(int hz) {
        if (hz == rate)
            return;
        rate = hz;
        int r = hz;
        if (r >= 59) {
            const int snap = ((r + 15) / 30) * 30;
            if (r - snap >= -1 && r - snap <= 1)
                r = snap;
        }
        while (r > 180)
            r = (r + 1) / 2;
        if (r < 60) {
            steps = 2;
            gap = 1;
        } else {
            int g = r, b = 30;
            while (b) {
                const int t = g % b;
                g = b;
                b = t;
            }
            steps = r / g;
            gap = 30 / g;
        }
        phase = 0;
    }
    int first() {
        const int start = phase + 1;
        const int count = (steps - phase - 1) / gap + 1;
        phase = phase + count * gap - steps;
        return start;
    }
};
static MotionLayers motion;
