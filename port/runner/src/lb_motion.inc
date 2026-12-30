// Motion is based exclusively on consecutive, rendered poses of the same unit.
// Discard history when there is no stable field or the camera has cut.
#include "lb_scene.h"
extern "C" uint8_t mv_kind[1024][2048];
extern "C" uint32_t mv_under[1024][2048];
extern "C" int mv_enabled();
extern "C" int mv_fast();
extern "C" int mv_poses();
#include "lb_phase.inc"
static unsigned moving_count = 0;
extern "C" unsigned mv_count() { return moving_count; }

// Units may touch, overlap and pass behind buildings, other units, fog and buttons. The
// tracker names each of them and gives its complete picture, so nothing is guessed from
// the finished picture: it only has to agree wherever the unit can be seen. A picture in
// between is then put together from the back to the front, like the game's own layer:
// the ground without the moving units, then each unit followed by whatever covers it.
// A unit for which this is not exact stays where the game drew it, all others move on.
struct MotionLayers {
    static constexpr int reach = 7;   // the fastest unit's way in one step, with a margin
    static constexpr int rows = 768;  // spare texture rows for the cutouts
    static constexpr int widest = 48; // figures only, no ships or buildings
    struct Seen {
        int id = -1, x = 0, y = 0, w = 0, h = 0, px = 0, py = 0, stamp = 0;
        std::vector<uint32_t> look;
    };
    Seen seen[3][256];
    struct Piece {
        int id, x, y, w, h, dx, dy;
        const uint32_t* look;
        int thing;
        bool bar;
        int sx = 0, sy = 0, gx = 0, gy = 0;
        std::vector<uint32_t> between{};
        // What stands in front of it on its way, at rest.
        int cx = 0, cy = 0, cw = 0, ch = 0, cover = -1, ax = 0, ay = 0;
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

  private:
    struct Local {
        int x, y, w, h; // picture coordinates
        bool moves;
    };
    const Scene* scene = nullptr;
    int width = 0, height = 0, last_left = 0, last_top = 0;
    std::vector<Local> at;
    std::vector<int> order, loose;    // sprites from the back; everything else
    std::vector<int> nearby;          // the part of loose around one sprite
    std::vector<uint16_t> top, still; // front sprite of a pixel, with and without movers
    std::vector<uint32_t> covers;

    bool in_front(int a, int b) const {
        const auto &p = scene->things[a], &q = scene->things[b];
        return p.front != q.front ? p.front < q.front : a < b;
    }
    uint32_t colour(int thing, int x, int y) const {
        const auto& a = at[thing];
        return scene->pixels[scene->things[thing].look + (y - a.y) * a.w + x - a.x];
    }
    // Calls f(x, y) for the part of a rectangle that lies in the picture.
    template <class F> void each(int x, int y, int w, int h, F f) const {
        for (int j = std::max(0, y); j < std::min(height, y + h); ++j)
            for (int i = std::max(0, x); i < std::min(width, x + w); ++i)
                f(i, j);
    }
    void paint(std::vector<uint16_t>& map, bool movers) {
        for (int k : order) {
            const auto& a = at[k];
            if (!movers && a.moves)
                continue;
            const auto* look = scene->pixels.data() + scene->things[k].look;
            for (int j = std::max(0, -a.y); j < std::min(a.h, height - a.y); ++j) {
                auto* to = map.data() + (a.y + j) * width + a.x;
                for (int i = std::max(0, -a.x); i < std::min(a.w, width - a.x); ++i)
                    if (look[j * a.w + i])
                        to[i] = k + 1;
            }
        }
    }
    // Only around sprites, nothing else is ever looked up.
    void clear(std::vector<uint16_t>& map) {
        map.resize(width * height);
        for (const auto* list : {&order, &loose})
            for (int k : *list) {
                const auto& a = at[k];
                const int x0 = std::max(0, a.x - reach), x1 = std::min(width, a.x + a.w + reach);
                if (scene->things[k].look < 0 || x0 >= x1)
                    continue;
                for (int j = std::max(0, a.y - reach); j < std::min(height, a.y + a.h + reach); ++j)
                    std::fill_n(map.begin() + j * width + x0, x1 - x0, uint16_t(0));
            }
    }
    // Something without a picture of its own that covers this pixel of a sprite:
    // 2 opaque, 1 only half transparent, 0 nothing.
    int hidden(int thing, int x, int y) const {
        int found = 0;
        for (int k : nearby) {
            const auto& s = scene->things[k];
            if (x < at[k].x || y < at[k].y || x >= at[k].x + at[k].w || y >= at[k].y + at[k].h ||
                s.front > scene->things[thing].front)
                continue;
            if (s.alpha == 31)
                return 2;
            found = 1;
        }
        return found;
    }
    // Wherever a sprite is in front, the finished picture has to show it: this one, or
    // with -1 every sprite in the rectangle.
    const char* disagrees(int only, int l, int t, int w, int h, const uint32_t* src) {
        const char* why = nullptr;
        nearby.clear();
        for (int j : loose)
            if (at[j].x < l + w && at[j].x + at[j].w > l && at[j].y < t + h &&
                at[j].y + at[j].h > t)
                nearby.push_back(j);
        each(l, t, w, h, [&](int x, int y) {
            const int k = top[y * width + x] - 1;
            if (why || k < 0 || (only >= 0 && k != only) || qol_ui[y][x] || mv_kind[y][x] == 4)
                return;
            if (mv_kind[y][x] == 132 && (src[y * width + x] | 0xff000000u) == colour(k, x, y))
                return;
            const int by = hidden(k, x, y);
            if (by < 2)
                why = by ? "glass" : "look";
        });
        return why;
    }

  public:
    void collect(const uint32_t* src, int w, int h, int left, int top_row, bool continuous) {
        reset();
        const bool scroll = left != last_left || top_row != last_top;
        last_left = left;
        last_top = top_row;
        scene = mv_enabled() ? motion_scene() : nullptr;
        if (!scene)
            return;
        width = w;
        height = h;
        const auto& things = scene->things;
        const int n = std::min<int>(things.size(), 65534);
        at.resize(n);
        order.clear();
        loose.clear();
        int x0 = w, y0 = h, x1 = 0, y1 = 0; // around all units
        for (int k = 0; k < n; ++k) {
            const auto& s = things[k];
            at[k] = {s.l - left, s.t - top_row, s.r - s.l, s.b - s.t, false};
            if (s.id < 0)
                continue;
            x0 = std::min(x0, at[k].x - reach);
            y0 = std::min(y0, at[k].y - reach);
            x1 = std::max(x1, at[k].x + at[k].w + reach);
            y1 = std::max(y1, at[k].y + at[k].h + reach);
        }
        for (int k = 0; k < n; ++k) {
            const auto& a = at[k];
            if (a.x < x1 && a.y < y1 && a.x + a.w > x0 && a.y + a.h > y0)
                (things[k].look >= 0 ? order : loose).push_back(k);
        }
        std::sort(order.begin(), order.end(), [&](int a, int b) { return in_front(b, a); });
        // Everybody stands still: nothing to put together, only to remember.
        if (!continuous || std::none_of(order.begin(), order.end(), [&](int k) { return stirs(k); })) {
            remember();
            return;
        }
        // Sprites at rest that the picture does not show as they are count as unknown.
        for (int pass = 0; pass < 2; ++pass) {
            clear(top);
            paint(top, true);
            const size_t before = order.size();
            if (!pass)
                std::erase_if(order, [&](int k) {
                    if (things[k].id >= 0 ||
                        !disagrees(k, at[k].x, at[k].y, at[k].w, at[k].h, src))
                        return false;
                    loose.push_back(k);
                    return true;
                });
            if (order.size() == before)
                break;
        }
        choose(src, scroll, continuous);
        if (items.empty())
            return;
        clear(still);
        paint(still, false);
        covers.clear();
        for (auto& p : items)
            cover(p, src);
    }

  private:
    void choose(const uint32_t* src, bool scroll, bool continuous) {
        const auto& things = scene->things;
        const auto* pixels = scene->pixels.data();
        struct Step {
            int dx = 0, dy = 0;
            const char* why = "new";
            bool known = false, shifted = false, stirs = false;
            int cost = 0; // spare texture pixels, with the bars
        } step[256];
        for (int k : order) {
            const auto& s = things[k];
            if (s.id < 0 || s.part)
                continue;
            const auto& a = at[k];
            const auto& last = seen[0][s.id & 255];
            if (!continuous || last.id != s.id || last.stamp != tick - 1 || last.w != a.w ||
                last.h != a.h)
                continue;
            // The way comes from the game's memory. The sprite follows it to the rounded
            // pixel, but a turn or a blow also shifts the sprite around the unit.
            const int sx = s.l - last.x, sy = s.t - last.y;
            const double mx = (s.px - last.px) / 4096., my = (s.py - last.py) / 4096.;
            const bool shifted = std::fabs(sx - mx) > 1 || std::fabs(sy - my) > 1;
            const int dx = shifted ? std::lround(mx) : sx, dy = shifted ? std::lround(my) : sy;
            const char* why = std::max(abs(dx), abs(dy)) > reach ? "far"
                              : a.w < 12 || a.h < 12 || a.w > widest || a.h > widest
                                  ? "size"
                                  : refuse(k, src, dx, dy, scroll);
            if (!why && scroll && shifted)
                why = std::max(abs(sx), abs(sy)) > reach ? "far" : refuse(k, src, sx, sy, scroll);
            step[s.id & 255] = {dx, dy, why, true, shifted};
        }
        // A bar is rounded on its own and can be a column ahead of its unit.
        auto way = [&](int k) {
            const auto& s = things[k];
            const auto& go = step[s.id & 255];
            const auto& last = seen[s.part][s.id & 255];
            const int dx = s.l - last.x, dy = s.t - last.y;
            const bool own = s.part && last.id == s.id && last.stamp == tick - 1 &&
                             abs(dx - go.dx) <= 2 && abs(dy - go.dy) <= 2;
            return own ? std::pair(dx, dy) : std::pair(go.dx, go.dy);
        };
        // A unit without its bar would look torn, so both can move or none.
        for (int k : order) {
            const auto& s = things[k];
            if (s.id < 0 || !s.part || step[s.id & 255].why)
                continue;
            const auto [dx, dy] = way(k);
            if (std::max(abs(dx), abs(dy)) > reach)
                step[s.id & 255].why = "far";
            else if (dx || dy)
                step[s.id & 255].why = refuse(k, src, dx, dy, scroll);
        }
        // Two sprites sharing the same (part, id & 255) history slot cannot be tracked.
        bool used[3][256]{};
        for (int k : order) {
            const auto& s = things[k];
            if (s.id < 0)
                continue;
            if (used[s.part][s.id & 255])
                step[s.id & 255].why = "unclear";
            used[s.part][s.id & 255] = true;
        }
        // What could belong to two units holds both, unless they go the same way.
        for (int k : order) {
            const auto& s = things[k];
            if (s.id < 0 || s.rival < 0)
                continue;
            auto &a = step[s.id & 255], &b = step[s.rival & 255];
            if (s.rival == s.id || a.dx != b.dx || a.dy != b.dy || a.known != b.known)
                a.why = b.why = "unclear";
        }
        // The spare rows are given to whole units, each with its bars: the picture, two
        // halves of a pose, the ground and the cover; a bar lies in a row of figures.
        for (int k : order) {
            const auto& s = things[k];
            if (s.id < 0)
                continue;
            const auto [dx, dy] = way(k);
            step[s.id & 255].stirs |= stirs(k);
            step[s.id & 255].cost += (5 * at[k].w + abs(dx)) * (std::max(at[k].h, 24) + abs(dy));
        }
        int room = (width + 32) * rows * 2 / 3;
        for (int k : order) {
            const auto& s = things[k];
            if (s.id < 0 || s.part || step[s.id & 255].why || !step[s.id & 255].stirs)
                continue;
            room -= step[s.id & 255].cost;
            if (room < 0)
                step[s.id & 255].why = "room";
        }
        // One of two possible owners stays: so does the other.
        for (bool more = true; more;) {
            more = false;
            for (int k : order) {
                const auto& s = things[k];
                if (s.id < 0 || s.rival < 0)
                    continue;
                auto &a = step[s.id & 255], &b = step[s.rival & 255];
                if (!a.why != !b.why) {
                    (a.why ? b : a).why = "unclear";
                    more = true;
                }
            }
        }
        for (int k : order) {
            const auto& s = things[k];
            if (s.id < 0)
                continue;
            const auto& a = at[k];
            auto& go = step[s.id & 255];
            const auto& last = seen[s.part][s.id & 255];
            const auto* look = pixels + s.look;
            const auto [dx, dy] = way(k);
            Piece p{s.id, a.x, a.y, a.w, a.h, dx, dy, look, k, s.part != 0};
            const int distance = std::max(abs(p.dx), abs(p.dy)), size = a.w * a.h;
            if (!p.bar && !go.why && !go.shifted && mv_poses() &&
                std::memcmp(look, last.look.data(), size * 4)) {
                int area = 0, match = 0, common = 0;
                for (int i = 0; i < size; ++i) {
                    area += look[i] != 0;
                    common += look[i] && last.look[i];
                    match += look[i] && look[i] == last.look[i];
                }
                if (area >= 20 && match < area - 3 && common * 100 >= area * 75 &&
                    match * 100 >= area * 38 &&
                    phase_between(last.look.data(), look, a.w, a.h, 0, p.between) && log)
                    std::fprintf(stderr, "[pose] id=%d tick=%d travel=%d\n", s.id, tick, distance);
            }
            if (!go.why && (p.dx || p.dy || !p.between.empty())) {
                at[k].moves = true;
                travel = std::max(travel, distance);
                items.push_back(std::move(p));
            }
            if (log && go.known && distance && !s.part)
                std::fprintf(stderr, "[unit-motion] %d at=%d,%d step=%d,%d accepted=%d why=%s%s\n",
                             s.id, a.x, a.y, go.dx, go.dy, int(!go.why), go.why ? go.why : "-",
                             go.shifted ? " shifted" : "");
        }
        remember();
    }
    // Has it changed since the last step, as far as that is known?
    bool stirs(int k) const {
        const auto& s = scene->things[k];
        const auto& a = at[k];
        if (s.id < 0)
            return false;
        const auto& last = seen[s.part][s.id & 255];
        if (last.id != s.id || last.stamp != tick - 1 || last.w != a.w || last.h != a.h)
            return false;
        return last.x != s.l || last.y != s.t || last.px != s.px || last.py != s.py ||
               (!s.part && mv_poses() &&
                std::memcmp(scene->pixels.data() + s.look, last.look.data(), a.w * a.h * 4));
    }
    // For the next step. Of two in one place neither is known then.
    void remember() {
        bool used[3][256]{};
        for (int k : order) {
            const auto& s = scene->things[k];
            if (s.id < 0)
                continue;
            if (used[s.part][s.id & 255])
                seen[s.part][s.id & 255].stamp = -1;
            else
                remember(k);
            used[s.part][s.id & 255] = true;
        }
    }
    void remember(int k) {
        const auto& s = scene->things[k];
        const auto& a = at[k];
        auto& last = seen[s.part][s.id & 255];
        last.id = s.id;
        last.x = s.l;
        last.y = s.t;
        last.w = a.w;
        last.h = a.h;
        last.px = s.px;
        last.py = s.py;
        last.stamp = tick;
        if (!s.part) {
            const auto* look = scene->pixels.data() + s.look;
            last.look.assign(look, look + a.w * a.h);
        }
    }
    // Why this unit has to stay where the game drew it, or null.
    const char* refuse(int k, const uint32_t* src, int dx, int dy, bool scroll) {
        const auto& a = at[k];
        const auto& s = scene->things[k];
        const int x = a.x - std::max(0, dx), y = a.y - std::max(0, dy), w = a.w + abs(dx),
                  h = a.h + abs(dy);
        // The strip that scrolls out of the picture comes from the last one, where the
        // unit still stands. The same holds for the ground behind a button.
        if (scroll && (x < 0 || y < 0 || x + w > width || y + h > height))
            return "edge";
        // The ground behind the unit is known, but not a tree or a cloud behind it.
        for (int j : loose) {
            const auto& o = at[j];
            if (o.x >= x + w || o.x + o.w <= x || o.y >= y + h || o.y + o.h <= y)
                continue;
            // What shines through something half transparent changes with the unit.
            if (scene->things[j].alpha < 31)
                return "glass";
            if (scene->things[j].back >= s.front)
                return "behind";
            // An opaque model in front has no sprite mask; if it shares a pixel colour
            // with a sprite behind or on this unit, pack and cover cannot tell them apart.
            const int ix0 = std::max(0, std::max(x, o.x));
            const int ix1 = std::min(width, std::min(x + w, o.x + o.w));
            const int iy0 = std::max(0, std::max(y, o.y));
            const int iy1 = std::min(height, std::min(y + h, o.y + o.h));
            for (int py = iy0; py < iy1; ++py)
                for (int px = ix0; px < ix1; ++px) {
                    const int i = py * width + px;
                    if (mv_kind[py][px] == 132 && !qol_ui[py][px] && top[i]) {
                        const int t = top[i] - 1;
                        if (!in_front(t, k) && (src[i] | 0xff000000u) == colour(t, px, py))
                            return "model";
                    }
                }
        }
        const char* why = nullptr;
        each(x, y, w, h, [&](int i, int j) {
            const int kind = mv_kind[j][i];
            if (scroll && qol_ui[j][i])
                why = "button";
            else if (!qol_ui[j][i] && kind != 1 && kind != 2 && kind != 4 && kind != 132)
                why = "layer";
        });
        // What cover() would take for something in front may be a sprite behind the unit.
        return why ? why : disagrees(-1, x, y, w, h, src);
    }
    // Everything that stands in front of the unit on its way stays in place above it.
    void cover(Piece& p, const uint32_t* src) {
        p.cx = std::max(0, p.x - std::max(0, p.dx));
        p.cy = std::max(0, p.y - std::max(0, p.dy));
        p.cw = std::min(width, p.x + p.w - std::min(0, p.dx)) - p.cx;
        p.ch = std::min(height, p.y + p.h - std::min(0, p.dy)) - p.cy;
        if (p.cw <= 0 || p.ch <= 0)
            return;
        const int start = covers.size();
        covers.resize(start + p.cw * p.ch);
        auto* to = covers.data() + start;
        bool any = false;
        each(p.cx, p.cy, p.cw, p.ch, [&](int x, int y) {
            const int i = y * width + x, kind = mv_kind[y][x];
            const uint32_t now = src[i] | 0xff000000u;
            uint32_t c = 0;
            if (kind == 2 && !qol_ui[y][x])
                return;
            if (qol_ui[y][x] || kind != 132 || !top[i] || now != colour(top[i] - 1, x, y))
                c = now;
            else if (still[i] && in_front(still[i] - 1, p.thing))
                c = colour(still[i] - 1, x, y);
            to[(y - p.cy) * p.cw + x - p.cx] = c;
            any |= c != 0;
        });
        if (any)
            p.cover = start;
        else
            covers.resize(start);
    }

  public:
    // Pack the cutouts in spare texture rows, with the ground that shows once a unit has
    // left its place. The working texture is private to the renderer, never the guest.
    bool pack(uint32_t* pixels, int pitch, int pad, int h, int& used, const uint32_t* src, int w) {
        int sx = 0, base = used, tall = 0;
        auto place = [&](int cols, int lines, int& x, int& y) {
            if (sx + cols > pitch) {
                base += tall;
                tall = sx = 0;
            }
            x = sx;
            y = base;
            sx += cols;
            tall = std::max(tall, lines);
            return base + lines <= 2 * h + 2 * pad + rows;
        };
        for (auto& p : items) {
            if (!place(p.between.empty() ? p.w : 3 * p.w, p.h, p.sx, p.sy) ||
                !place(p.w, p.h, p.gx, p.gy))
                return false;
            for (int j = 0; j < p.h; ++j) {
                std::fill_n(pixels + (p.gy + j) * pitch + p.gx, p.w, 0);
                auto* strip = pixels + (p.sy + j) * pitch + p.sx;
                std::memcpy(strip, p.look + j * p.w, p.w * sizeof(*strip));
                if (!p.between.empty())
                    std::memcpy(strip + p.w, p.between.data() + j * p.w * 2,
                                p.w * 2 * sizeof(*strip));
            }
            each(p.x, p.y, p.w, p.h, [&](int x, int y) {
                const int i = y * w + x;
                if (top[i] != p.thing + 1 || mv_kind[y][x] != 132 || qol_ui[y][x] ||
                    (src[i] | 0xff000000u) != p.look[(y - p.y) * p.w + x - p.x])
                    return;
                pixels[(p.gy + y - p.y) * pitch + p.gx + x - p.x] =
                    still[i] ? colour(still[i] - 1, x, y) : mv_under[y][x] | 0xff000000u;
            });
        }
        for (auto& p : items) {
            if (p.cover < 0)
                continue;
            if (!place(p.cw, p.ch, p.ax, p.ay))
                return false;
            for (int j = 0; j < p.ch; ++j)
                std::memcpy(pixels + (p.ay + j) * pitch + p.ax,
                            covers.data() + p.cover + j * p.cw, p.cw * sizeof(*pixels));
        }
        used = base + tall;
        return true;
    }
    int draw(SDL_Renderer* ren, SDL_Texture* atlas, int k, int sx, int sy, int pos, int steps) {
        int err = 0;
        for (auto& p : items) {
            SDL_Rect cut{p.gx, p.gy, p.w, p.h};
            SDL_Rect rest{p.x * k + sx, p.y * k + sy, p.w * k, p.h * k};
            err |= SDL_RenderCopy(ren, atlas, &cut, &rest);
        }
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
            if (p.cover >= 0) {
                SDL_Rect cut{p.ax, p.ay, p.cw, p.ch};
                SDL_Rect rest{p.cx * k + sx, p.cy * k + sy, p.cw * k, p.ch * k};
                err |= SDL_RenderCopy(ren, atlas, &cut, &rest);
            }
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
