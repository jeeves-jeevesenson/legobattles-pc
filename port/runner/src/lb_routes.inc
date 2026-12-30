// lb_routes.inc - ground a unit can stand on, and the way there.
//
// Part of legobattles-decomp. Included by lb_patches.cpp, which supplies the
// guest memory access (bus_read_*, guest_ptr, entity_of_handle).
//
// THE TWO FAULTS (read in the cartridge's code).
//
//  * A group order gives units cells without asking what is on them. The
//    slots of "Smarter Unit Movement" are checked for the map's bounds and the
//    area only, so units were sent into trees, walls and buildings.
//  * A unit walks a straight line. SegmentedVectorPlotter::v03 (0x020569B4)
//    asks FUN_02056A74 for a point five to ten cells ahead on the line to the
//    target, once per cell walked. Only when a step is blocked does
//    AstarPlotter::v02 (0x02055F38) turn to the route planner, and the request
//    (0x02056208) is for that near point, not for the target. So a unit
//    walks into a closed lane to its end before it turns round.
//
// THE RULE. Trees, water, mountains and buildings are permanent ground: this
// file reads them as the cartridge does (FUN_02001938: the terrain class at
// map+0x2E8 through the unit's own bytes, FUN_02001510, and the occupancy
// layers the unit stands in). So is the ground outside the rectangle a mission
// keeps its units in (FUN_0205C034). Units do not count for the way, walking or
// standing: the cartridge waits, sidesteps and plans round them as ever. So the
// open line and the search go by the same measure.
//
//  * lb_routes::slot spreads a group over the cells nearest to the click it can
//    walk to. Whoever is last on the way gets the cell he comes to first, so the
//    front walks furthest in and nobody has to pass one who has arrived. Who
//    stands on one of the cells already keeps it. When somebody would be shut
//    out all the same (looked at for up to 64 units), the order stays as it was
//    before this rule: the block of Smarter Unit Movement.
//  * lb_routes::steer looks along the straight line. When no permanent ground is
//    on it the unit stays on it, whoever stands there. Only a near point that the
//    cartridge rounds into a tree or a wall beside it is put back on the line.
//    Otherwise the near point is taken from the shortest way round.
//
// NOT CHANGED. An attack order without a target entity fells the trees in its
// way (FUN_0206147C), so it keeps its straight line. A ranged unit heads for the
// point of its range that is nearest to itself (FUN_0207FD08), so it shoots
// across water as before.
//
// THE SAME EVERY TIME. Inputs are the command, the entity pool, the map and the
// simulation tick. Integer arithmetic only, a fixed order for equal choices, and
// a cache whose contents depend on nothing else.

namespace lb_routes {

constexpr uint32_t kMapPtr = 0x02156CB0u, kGridPtr = 0x02155224u, kRowTabLit = 0x0207E188u,
                   kLayerMaskLit = 0x0207E42Cu, kGamePtr = 0x021553D8u,
                   kPoolPtr = 0x02155028u, kViewLit = 0x0205C250u, kAttackOrder = 0x02149838u;
constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr int kCellW = 24 * 4096, kCellH = 16 * 4096;   // a cell, in the units of a position
constexpr int kStep[8][2] = {{0, -1}, {-1, 0}, {1, 0}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
constexpr uint32_t kCost[8] = {16, 24, 24, 16, 29, 29, 29, 29};   // a cell is 24 x 16 pixels

inline int iabs(int v) { return v < 0 ? -v : v; }
inline int far_of(int dx, int dy) { return iabs(dx) > iabs(dy) ? iabs(dx) : iabs(dy); }

inline uint32_t unit_record(uint32_t e) {
    const uint32_t holder = bus_read_u32(e + 0xE0u);
    const uint32_t rec = guest_ptr(holder) ? bus_read_u32(holder + 4u) : 0u;
    return guest_ptr(rec) ? rec : 0u;
}
inline void footprint(uint32_t rec, int* w, int* h) {
    static const uint8_t kFoot[11][2] = {{1, 1}, {2, 2}, {3, 3}, {2, 3}, {2, 6}, {2, 9},
                                         {3, 2}, {6, 2}, {9, 2}, {1, 4}, {4, 1}};
    const uint8_t foot = rec ? bus_read_u8(rec + 0x1Du) : 0u;
    if (foot < 1u || foot > 11u) return;
    *w = kFoot[foot - 1u][0];
    *h = kFoot[foot - 1u][1];
}
inline int unit_category(uint32_t e) {
    const uint32_t bp = bus_read_u32(e + 0x160u);
    const uint32_t rec = guest_ptr(bp) ? bus_read_u32(bp + 8u) : 0u;
    return guest_ptr(rec) ? (int)bus_read_u8(rec + 0x5Cu) : -1;
}

// From cell (x, y) a ranged unit reaches the one it is ordered to attack
// (FUN_0206209C: the distance to the nearest cell of the target).
inline bool shoots_from(uint32_t e, int x, int y) {
    const uint32_t bp = bus_read_u32(e + 0x160u), rec = guest_ptr(bp) ? bus_read_u32(bp + 8u) : 0u;
    const int range = guest_ptr(rec) ? bus_read_u8(rec + 0x6Fu) : 0;
    for (const uint32_t slot : {0xF4u, 0xF8u}) {
        const uint32_t order = bus_read_u32(e + slot);
        if (range < 2 || !guest_ptr(order) || bus_read_u32(order) != kAttackOrder) continue;
        const uint32_t target = bus_read_u32(order + 0x20u) == 1u ? entity_of_handle(bus_read_u16(order + 0x2Cu)) : 0u;
        if (!target) continue;
        int w = 1, h = 1;
        footprint(unit_record(target), &w, &h);
        const int tx = bus_read_u8(target + 0x128u), ty = bus_read_u8(target + 0x129u);
        const int dx = x < tx ? tx - x : x >= tx + w ? x - tx - w + 1 : 0;
        const int dy = y < ty ? ty - y : y >= ty + h ? y - ty - h + 1 : 0;
        if (dx * dx + dy * dy <= range * range) return true;
    }
    return false;
}

inline uint32_t sim_tick() {
    const uint32_t game = bus_read_u32(kGamePtr);
    return guest_ptr(game) ? bus_read_u32(game + 0x8B4u) : 0u;
}
inline bool fells_its_way(uint32_t e) {
    for (const uint32_t slot : {0xF4u, 0xF8u}) {
        const uint32_t order = bus_read_u32(e + slot);
        if (guest_ptr(order) && bus_read_u32(order) == kAttackOrder && !bus_read_u32(order + 0x20u)) return true;
    }
    return false;
}

// The rectangle a mission keeps its units in: the first and last cell of each
// axis. The whole map when there is none.
struct Limits {
    int x0 = 0, y0 = 0, x1 = 255, y1 = 255;
    bool operator==(const Limits& o) const { return x0 == o.x0 && y0 == o.y0 && x1 == o.x1 && y1 == o.y1; }
};
inline Limits limits() {
    Limits l;
    const uint32_t at = bus_read_u32(kViewLit), view = guest_ptr(at) ? bus_read_u32(at) : 0u;
    if (!guest_ptr(view)) return l;
    const Limits r{bus_read_u8(view + 0x154u), bus_read_u8(view + 0x155u), bus_read_u8(view + 0x15Cu),
                   bus_read_u8(view + 0x15Du)};
    return r.x1 > r.x0 && r.y1 > r.y0 ? r : l;
}

// What a kind of unit can stand on: terrain classes 0..5 as bits, its
// occupancy layers, its footprint (its cell is the top left one), and whether
// the mission's rectangle holds it.
struct Body {
    uint8_t terrain = 0, layers = 0;
    uint8_t w = 1, h = 1;
    bool held = false;
    bool operator==(const Body& o) const {
        return terrain == o.terrain && layers == o.layers && w == o.w && h == o.h && held == o.held;
    }
};
constexpr uint8_t kAllTerrain = 0x0Fu;   // grass, trees, stone and water: it flies

inline bool body_of(uint32_t e, Body* out) {
    const uint32_t rec = unit_record(e);
    if (!rec) return false;
    Body b;
    b.terrain = (uint8_t)((bus_read_u8(rec + 0x16u) ? 1 : 0) | (bus_read_u8(rec + 0x19u) ? 2 : 0) |
                          (bus_read_u8(rec + 0x17u) ? 4 : 0) | (bus_read_u8(rec + 0x18u) ? 8 : 0) |
                          (bus_read_u8(rec + 0x79u) == 1u ? 32 : 0));   // docs/463: Mountains
    const uint8_t forced = bus_read_u8(rec + 0x53u);                    // docs/488: Collision layer
    b.layers = forced >= 1u && forced <= 7u
                   ? forced
                   : (uint8_t)((bus_read_u8(rec + 0x1Au) ? 1 : 0) | (bus_read_u8(rec + 0x1Bu) ? 2 : 0) |
                               (bus_read_u8(rec + 0x1Cu) ? 4 : 0));
    if (!b.layers) b.layers = 1u;                                       // docs/471
    int w = 1, h = 1;
    footprint(rec, &w, &h);
    b.w = (uint8_t)w;
    b.h = (uint8_t)h;
    // FUN_0205C034: the unit's own flag, or that of the unit it belongs to. One
    // that is outside may walk in.
    const uint32_t leader = entity_of_handle(bus_read_u16(e + 0x114u));
    if (bus_read_u8(e + 0x159u) || (leader && bus_read_u8(leader + 0x159u))) {
        const Limits l = limits();
        const int x = bus_read_u8(e + 0x128u), y = bus_read_u8(e + 0x129u);
        b.held = x >= l.x0 && y >= l.y0 && x + b.w - 1 <= l.x1 && y + b.w - 1 <= l.y1;
    }
    *out = b;
    return true;
}

// The map and the occupation grid as they are now.
struct Ground {
    int w = 0, h = 0;
    uint32_t map = 0, terrain = 0, area = 0;
    uint32_t grid = 0, rows = 0, bits[3] = {}, handles[3] = {};
    uint8_t mask[3] = {}, shift[3] = {};
    Limits limit;

    bool load() {
        map = bus_read_u32(kMapPtr);
        if (!guest_ptr(map)) return false;
        w = bus_read_u8(map + 0x14u);
        h = bus_read_u8(map + 0x15u);
        terrain = bus_read_u32(map + 0x2E8u);
        area = bus_read_u32(map + 0x2ECu);
        if (w < 1 || h < 1 || w > 128 || h > 128 || !guest_ptr(terrain) || !guest_ptr(area)) return false;
        grid = bus_read_u32(kGridPtr);
        rows = bus_read_u32(kRowTabLit);
        const uint32_t masks = bus_read_u32(kLayerMaskLit);
        if (!guest_ptr(grid) || !guest_ptr(rows) || !guest_ptr(masks)) return false;
        for (uint32_t l = 0; l < 3u; ++l) {
            const uint32_t L = grid + 0x24u * l, object = bus_read_u32(L + 4u);
            bits[l] = guest_ptr(object) ? bus_read_u32(object + 4u) : 0u;
            handles[l] = bus_read_u32(L + 0x10u);
            if (!guest_ptr(bits[l]) || !guest_ptr(handles[l])) return false;
            mask[l] = bus_read_u8(masks + bus_read_u8(L));
            shift[l] = bus_read_u8(L + 8u);
        }
        limit = limits();
        return true;
    }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    uint8_t area_at(int x, int y) const { return bus_read_u8(area + (uint32_t)(y * w + x)); }

    // Visits who holds a cell in the given layers: f(entity), 0 when several do.
    template <class F>
    void occupants(int x, int y, uint8_t layers, F&& f) const {
        if ((int16_t)bus_read_u16(grid + 0x84u + 2u * (uint32_t)y) <= 0) return;
        const uint32_t at = (uint32_t)x + bus_read_u16(rows + 2u * (uint32_t)y);
        for (uint32_t l = 0; l < 3u; ++l) {
            if (!((layers >> l) & 1u)) continue;
            const int n = (bus_read_u8(bits[l] + at) & mask[l]) >> shift[l];
            if (n) f(n == 1 ? entity_of_handle(bus_read_u16(handles[l] + 2u * at)) : 0u);
        }
    }
    // Permanent ground: terrain the unit cannot enter, or a building or a wall. A
    // finished bridge is in a layer of its own and the ground under it is stone
    // (0x02058750), so it is open. No map and no build list has a gate.
    bool open(int x, int y, const Body& b) const {
        const uint8_t c = bus_read_u8(terrain + (uint32_t)(y * w + x));
        if (c <= 5u && !((b.terrain >> c) & 1u)) return false;
        bool ok = true;
        occupants(x, y, b.layers, [&](uint32_t e) {
            const int cat = e ? unit_category(e) : -1;
            if (cat >= 7 && cat <= 0x13) ok = false;
        });
        return ok;
    }
    bool fits(int x, int y, const Body& b) const {
        if (x < 0 || y < 0 || x + b.w > w || y + b.h > h) return false;
        if (b.held && (x < limit.x0 || y < limit.y0 || x + b.w - 1 > limit.x1 || y + b.w - 1 > limit.y1)) return false;
        for (int j = 0; j < b.h; ++j)
            for (int i = 0; i < b.w; ++i)
                if (!open(x + i, y + j, b)) return false;
        return true;
    }
};

// The shortest way from every cell to one target, worked out only as far as it
// is asked for. Buckets instead of a heap: the order is the same everywhere.
// One step has to cost less than the ring is long.
constexpr uint32_t kRing = 64;
constexpr uint32_t kCorner = 12;   // past a closed corner: allowed, as in the cartridge's planner
inline uint32_t& settled() {       // cells worked out, to keep a step's cost down
    static uint32_t n = 0;
    return n;
}
struct Field {
    Ground ground;
    Body body;
    int tx = -1, ty = -1, reach = 0;   // reach: how near the target one can get
    uint32_t born = 0, used = 0;
    std::vector<uint32_t> dist;
    std::vector<uint8_t> fit;          // 0 not looked at, 1 fits, 2 does not
    std::vector<uint8_t> done;
    std::vector<uint16_t> bucket[kRing];
    uint32_t level = 0;
    int waiting = 0;

    bool fits(int x, int y) {
        if (!ground.inside(x, y)) return false;
        uint8_t& f = fit[(size_t)(y * ground.w + x)];
        if (!f) f = !ground.fits(x, y, body) ? 2u : 1u;
        return f != 2u;
    }
    bool step_ok(int x, int y, int d) { return fits(x + kStep[d][0], y + kStep[d][1]); }
    // Of a step that is allowed: it passes a closed corner.
    bool corner(int x, int y, int d) {
        return d >= 4 && (!fits(x + kStep[d][0], y) || !fits(x, y + kStep[d][1]));
    }
    uint32_t cost(int x, int y, int d) { return kCost[d] + (corner(x, y, d) ? kCorner : 0u); }
    void push(int x, int y, uint32_t cost) {
        const size_t at = (size_t)(y * ground.w + x);
        if (cost >= dist[at]) return;
        dist[at] = cost;
        bucket[cost % kRing].push_back((uint16_t)at);
        ++waiting;
    }
    bool start(const Ground& g, const Body& b, int x, int y) {
        ground = g;
        body = b;
        tx = x;
        ty = y;
        level = 0;
        waiting = 0;
        const size_t n = (size_t)(g.w * g.h);
        dist.assign(n, kNone);
        fit.assign(n, 0u);
        done.assign(n, 0u);
        for (auto& k : bucket) k.clear();
        // A target on closed ground (a building to attack, a tree): the ring of
        // cells round it that is open.
        for (reach = 0; reach <= 6; ++reach) {
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx) {
                    if (far_of(dx, dy) != reach || !fits(x + dx, y + dy)) continue;
                    push(x + dx, y + dy, (uint32_t)(iabs(dx) + iabs(dy)));
                }
            if (waiting) return true;
        }
        return false;
    }
    // Settles cells until (x, y) is known. kNone: there is no way.
    uint32_t distance(int x, int y) {
        const size_t want = (size_t)(y * ground.w + x);
        while (!done[want] && waiting) {
            auto& k = bucket[level % kRing];
            // Cells of equal cost are taken in the order they were found.
            for (size_t i = 0; i < k.size(); ++i) {
                const size_t at = k[i];
                --waiting;
                if (done[at] || dist[at] != level) continue;
                done[at] = 1u;
                ++settled();
                const int cx = (int)(at % (size_t)ground.w), cy = (int)(at / (size_t)ground.w);
                for (int d = 0; d < 8; ++d)
                    if (step_ok(cx, cy, d)) push(cx + kStep[d][0], cy + kStep[d][1], level + cost(cx, cy, d));
            }
            k.clear();
            ++level;
        }
        return done[want] ? dist[want] : kNone;
    }
};

// True when a unit can walk straight to the middle of a cell. (px, py) is its
// position as the game keeps it, in 1/4096 of a pixel: a whole pixel would do for
// the eye but clips corners. It stops looking within `reach` cells of the end. A
// cell's middle is at pixel (24 x, 16 y); a unit is in the cell whose middle is
// nearest. With `corners` it may pass exactly between two cells of which one or
// both are closed.
template <class Fits>
bool line_open(int px, int py, int x, int y, int reach, Fits&& fits, bool corners = false) {
    // In units where a cell is square, so the walk compares whole numbers.
    constexpr int kHalf = 24 * 4096, kCell = 2 * kHalf;
    const int ax = px * 2, ay = py * 3, bx = x * kCell, by = y * kCell;
    int cx = (ax + kHalf) / kCell, cy = (ay + kHalf) / kCell;
    const int dx = bx - ax, dy = by - ay, sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
    const int64_t adx = iabs(dx), ady = iabs(dy);
    for (int guard = 0; guard < 600; ++guard) {
        if (far_of(x - cx, y - cy) <= reach) return true;
        // The distance to the next edge on each axis, scaled to compare.
        const int64_t ex = adx ? (int64_t)iabs(cx * kCell + sx * kHalf - ax) * ady : -1;
        const int64_t ey = ady ? (int64_t)iabs(cy * kCell + sy * kHalf - ay) * adx : -1;
        const bool move_x = adx && (!ady || ex <= ey), move_y = ady && (!adx || ey <= ex);
        if (move_x && move_y && !corners && (!fits(cx + sx, cy) || !fits(cx, cy + sy))) return false;
        if (move_x) cx += sx;
        if (move_y) cy += sy;
        if (!move_x && !move_y) return true;
        if (far_of(x - cx, y - cy) <= reach) return reach > 0 || fits(cx, cy);
        if (!fits(cx, cy)) return false;
    }
    return false;
}

// ---- The way round ----------------------------------------------------------

// Which cells hang together for a kind of unit. A target that cannot be reached
// is answered from here: a search would look at the whole map to find out.
struct Islands {
    Body body;
    uint32_t born = 0, used = 0;
    bool live = false;
    int w = 0;
    std::vector<uint16_t> of;   // 0 closed

    void start(const Ground& g, const Body& b) {
        body = b;
        w = g.w;
        live = true;
        const size_t n = (size_t)(g.w * g.h);
        of.assign(n, 0u);
        static std::vector<uint8_t> fit;
        fit.assign(n, 0u);
        for (int y = 0; y < g.h; ++y)
            for (int x = 0; x < g.w; ++x) fit[(size_t)(y * g.w + x)] = g.fits(x, y, b);
        static std::vector<uint16_t> queue;
        uint16_t next = 0;
        for (size_t first = 0; first < n; ++first) {
            if (!fit[first] || of[first]) continue;
            of[first] = ++next;
            queue.assign(1, (uint16_t)first);
            for (size_t i = 0; i < queue.size(); ++i)
                for (int d = 0; d < 8; ++d) {
                    const int x = queue[i] % g.w + kStep[d][0], y = queue[i] / g.w + kStep[d][1];
                    if (!g.inside(x, y)) continue;
                    const size_t at = (size_t)(y * g.w + x);
                    if (!fit[at] || of[at]) continue;
                    of[at] = next;
                    queue.push_back((uint16_t)at);
                }
        }
    }
    uint16_t at(int x, int y) const {
        const size_t i = (size_t)(y * w + x);
        return x >= 0 && y >= 0 && x < w && i < of.size() ? of[i] : 0u;
    }
};

constexpr int kFields = 256, kKinds = 12;
constexpr uint32_t kFieldAge = 30;     // steps: a second. Trees fall and walls rise.
constexpr uint32_t kFieldStale = 300;  // when a step has done enough, an old answer is better than none
constexpr uint32_t kEnough = 16000;    // cells worked out in one step
constexpr int kShare = 8;              // cells between targets that share a field
struct Routes {
    Field field[kFields];
    Islands islands[kKinds];
    uint32_t map = 0, tick = 0, level = 0, settled_before = 0;
    unsigned searches = 0, detours = 0;
};
inline Routes& routes() {
    static Routes r;
    return r;
}
// Called after every step of the game, so another level, or the same one again,
// never meets the ways of the last one.
inline void watch() {
    Routes& r = routes();
    const uint32_t now = sim_tick(), map = bus_read_u32(kMapPtr);
    if (map != r.map || now < r.tick || now > r.tick + 30u) {   // or the rule was off for a while
        for (Field& f : r.field) f.tx = -1;
        for (Islands& i : r.islands) i.live = false;
        ++r.level;
    }
    if (now != r.tick || map != r.map) r.settled_before = settled();
    r.map = map;
    r.tick = now;
}
inline const Islands& islands(const Ground& g, const Body& b) {
    Routes& r = routes();
    Islands* oldest = &r.islands[0];
    for (Islands& i : r.islands) {
        if (i.live && i.body == b && i.w == g.w) {
            if (r.tick - i.born >= kFieldAge) {
                i.start(g, b);
                i.born = r.tick;
            }
            i.used = r.tick;
            return i;
        }
        if (i.live ? oldest->live && i.used < oldest->used : oldest->live) oldest = &i;
    }
    oldest->start(g, b);
    oldest->born = oldest->used = r.tick;
    return *oldest;
}
// The field for a target, or null when this step has done enough. A group's
// targets lie side by side, so a unit still far away follows a neighbour's: from
// there the straight line does the rest.
inline Field* field_to(const Ground& g, const Body& b, int x, int y, int ux, int uy) {
    Routes& r = routes();
    const uint32_t now = r.tick;
    Field *oldest = &r.field[0], *old = nullptr, *near = nullptr;
    int best = kShare + 1;
    const bool far_away = far_of(x - ux, y - uy) > 2 * kShare;
    for (Field& f : r.field) {
        if (f.tx < 0 ? oldest->tx >= 0 : (oldest->tx >= 0 && f.used < oldest->used)) oldest = &f;
        if (f.tx < 0 || !(f.body == b) || f.ground.w != g.w || !(f.ground.limit == g.limit)) continue;
        if (f.tx == x && f.ty == y) {
            if (now - f.born < kFieldAge) {
                f.used = now;
                return &f;
            }
            if (now - f.born < kFieldStale) old = &f;
        } else if (far_away && now - f.born < kFieldAge && !f.reach && far_of(f.tx - x, f.ty - y) < best) {
            best = far_of(f.tx - x, f.ty - y);
            near = &f;
        }
    }
    if (near && near->fits(ux, uy)) {
        const uint32_t far = near->distance(ux, uy);
        if (far != kNone && far >= 2u * kShare * 29u &&
            line_open(x * kCellW, y * kCellH, near->tx, near->ty, 0, [&](int cx, int cy) { return near->fits(cx, cy); })) {
            near->used = now;
            return near;
        }
    }
    // Half of it is kept for targets without any answer yet.
    if (settled() - r.settled_before >= (old ? kEnough / 2u : kEnough)) {
        if (old) old->used = now;
        return old;
    }
    if (old) oldest = old;
    ++r.searches;
    oldest->born = oldest->used = now;
    oldest->start(g, b, x, y);   // one that finds no open cell answers "no way"
    return oldest;
}

// Where a unit should head next on its way to (x, y). False: straight on, as the
// cartridge does. The point is at most seven cells away, which FUN_02056A74
// takes as it is.
inline bool steer(uint32_t e, int x, int y, int* nx, int* ny) {
    Body b;
    Ground g;
    if (!body_of(e, &b) || (b.terrain & kAllTerrain) == kAllTerrain || !g.load() || !g.inside(x, y)) return false;
    const int ux = bus_read_u8(e + 0x128u), uy = bus_read_u8(e + 0x129u);
    if (!g.inside(ux, uy) || (ux == x && uy == y) || fells_its_way(e)) return false;
    const int px = (int32_t)bus_read_u32(e + 0xECu), py = (int32_t)bus_read_u32(e + 0xF0u);
    if (px < 0 || py < 0 || iabs(px - ux * kCellW) > kCellW || iabs(py - uy * kCellH) > kCellH) return false;
    watch();
    const auto now_fits = [&](int cx, int cy) { return g.fits(cx, cy, b); };
    int reach = 0;
    while (reach < 6) {   // as Field::start: a target on closed ground
        bool any = false;
        for (int dy = -reach; dy <= reach && !any; ++dy)
            for (int dx = -reach; dx <= reach && !any; ++dx)
                any = far_of(dx, dy) == reach && now_fits(x + dx, y + dy);
        if (any) break;
        ++reach;
    }
    if (far_of(x - ux, y - uy) <= reach) return false;
    int lx = ux, ly = uy;        // the last cell of the line that is open
    int line[7][2], on_line = 0;   // and the next few
    const auto look = [&](int cx, int cy) {
        if (!now_fits(cx, cy)) return false;
        lx = cx;
        ly = cy;
        if (on_line < 7 && (cx != ux || cy != uy)) { line[on_line][0] = cx; line[on_line++][1] = cy; }
        return true;
    };
    // Better a point nobody stands on: the cartridge moves an occupied one to a
    // free cell nearby, which may lie behind a wall.
    const auto taken = [&](int cx, int cy) {
        bool any = false;
        g.occupants(cx, cy, b.layers, [&](uint32_t o) { any = any || o != e; });
        return any;
    };
    const bool open = line_open(px, py, x, y, reach, look);
    if (!open && shoots_from(e, lx, ly)) return false;   // it gets into range before that
    if (open) {
        // The straight way stays the cartridge's, whoever stands on it. Only its
        // near point is rounded to a cell beside the line. When that one leads into
        // something, it is a cell on the line itself, the farthest one if it can be.
        const int far = far_of(x - ux, y - uy);
        const int part = far >= 64 ? 0x143 : far >= 32 ? 0x28A : far >= 16 ? 0x529 : far >= 8 ? 0xAAB : 0x1000;
        const int cx = ux + (((x - ux) * part) >> 12), cy = uy + (((y - uy) * part) >> 12);
        if (far < 8 || line_open(px, py, cx, cy, 0, now_fits)) return false;
        int at = -1, free = -1;
        for (int i = 0; i < on_line; ++i) {
            if (!line_open(px, py, line[i][0], line[i][1], 0, now_fits)) continue;
            at = i;
            if (!taken(line[i][0], line[i][1])) free = i;
        }
        if (at < 0) return false;
        if (free >= 0) at = free;
        *nx = line[at][0];
        *ny = line[at][1];
        ++routes().detours;
        return true;
    }
    {
        const Islands& land = islands(g, b);
        const uint16_t here = land.at(ux, uy);
        bool any = false;
        for (int dy = -reach; dy <= reach && !any; ++dy)
            for (int dx = -reach; dx <= reach && !any; ++dx)
                any = far_of(dx, dy) == reach && g.inside(x + dx, y + dy) && here && land.at(x + dx, y + dy) == here;
        if (!any) return false;   // no way at all
    }

    Field* f = field_to(g, b, x, y, ux, uy);
    if (!f) return false;
    // Only through cells nearer to the target than its own, so that every cell it
    // comes to is a step forward. All of those are settled when its own is.
    const auto nearer = [&](int sx, int sy) {
        const size_t at = (size_t)(sy * g.w + sx), own = (size_t)(uy * g.w + ux);
        return now_fits(sx, sy) && (at == own || (f->done[at] && f->dist[at] < f->dist[own]));
    };
    int cx = ux, cy = uy, bx = -1, by = -1, fx = -1, fy = -1;
    for (int n = 0; n < 7; ++n) {
        if (n == 0 && (!f->fits(ux, uy) || f->distance(ux, uy) == kNone)) {
            // No way, or none a moment ago: look again only if the ground here
            // is not what the field remembers.
            if (f->fits(ux, uy) == now_fits(ux, uy)) return false;
            f->start(g, b, f->tx, f->ty);
            f->born = sim_tick();
            if (!f->fits(ux, uy) || f->distance(ux, uy) == kNone) return false;
        }
        uint32_t best = kNone;
        int to = -1, beside = 0;
        for (int d = 0; d < 8; ++d) {
            const int ax = cx + kStep[d][0], ay = cy + kStep[d][1];
            if (!f->step_ok(cx, cy, d)) continue;
            const uint32_t far = f->distance(ax, ay);
            if (far == kNone) continue;
            const uint32_t sum = far + f->cost(cx, cy, d);
            // Of equal ways the one closest to the straight line, not east first and
            // then across.
            const int off = iabs((ax - ux) * (y - uy) - (ay - uy) * (x - ux));
            if (sum < best || (sum == best && off < beside)) { best = sum; beside = off; to = d; }
        }
        if (to < 0 || f->dist[(size_t)(cy * g.w + cx)] < 32u) break;   // there
        const int tx = cx + kStep[to][0], ty = cy + kStep[to][1];
        if (n == 0 && f->born != sim_tick() && !now_fits(tx, ty)) {
            f->start(g, b, f->tx, f->ty);   // a wall went up since
            f->born = sim_tick();
            --n;
            continue;
        }
        // Past a closed corner from middle to middle only: that step alone.
        const bool corner = f->corner(cx, cy, to);
        if (corner && n > 0) break;
        cx = tx;
        cy = ty;
        if (!line_open(px, py, cx, cy, 0, nearer, corner)) break;
        bx = cx;
        by = cy;
        if (!taken(cx, cy)) { fx = cx; fy = cy; }
        if (corner) break;
    }
    if (bx < 0) {
        // Off the middle of its cell a unit may not see past a corner: through the
        // open cell beside it first. Never to its own cell: the cartridge takes
        // that for no distance at all, and the unit stands still for good.
        if (cx == ux && cy == uy) return false;   // there
        bx = cx;
        by = cy;
        if (cx != ux && cy != uy) {
            if (now_fits(cx, uy)) by = uy;
            else if (now_fits(ux, cy)) bx = ux;
        }
    }
    *nx = fx >= 0 ? fx : bx;
    *ny = fx >= 0 ? fy : by;
    ++routes().detours;
    return true;
}

// ---- A group's cells --------------------------------------------------------

struct Group {
    uint32_t command = 0, tick = 0, level = 0;
    int32_t last = -1, count = 0;
    int x = -1, y = -1;
    bool solved = false;
    uint16_t handle[256] = {};
    int16_t cell[256][2] = {};
};
struct Mover {
    int index;
    Body body;
    int x, y;
    uint32_t far;
    uint16_t land = 0;
    int place = -1;
};

// Cells for the units of one order that share a kind of ground. The cells nearest
// to the click are taken, and whoever has the longest way gets the one he comes to
// first. So the front of a group walks furthest in, and nobody has to pass one who
// has arrived. False when somebody would be shut out all the same. `used`: cells
// given away.
inline bool place(Group& o, const Ground& g, const uint32_t* member, std::vector<Mover>& movers,
                  std::vector<uint8_t>& used) {
    Body all = movers[0].body;     // ground that carries every one of them
    for (const Mover& m : movers) {
        all.terrain &= m.body.terrain;
        all.layers |= m.body.layers;
        all.held = all.held || m.body.held;
    }
    all.w = all.h = 1;
    const auto in_group = [&](uint32_t e) {
        for (int i = 0; i < o.count; ++i)
            if (member[i] && member[i] == e) return true;
        return false;
    };

    // The clicked cell, or the open one nearest to it when a tree, a building or
    // water is there.
    static Field from_target;
    int ax = o.x, ay = o.y;
    const bool any = from_target.start(g, all, ax, ay);
    if (any && from_target.reach) {
        // Of the open ring, the cell nearest to the units.
        int best = 0x7FFFFFFF, bx = ax, by = ay;
        for (int dy = -from_target.reach; dy <= from_target.reach; ++dy)
            for (int dx = -from_target.reach; dx <= from_target.reach; ++dx) {
                if (far_of(dx, dy) != from_target.reach || !from_target.fits(o.x + dx, o.y + dy)) continue;
                int sum = 0;
                for (const Mover& m : movers) sum += far_of(o.x + dx - m.x, o.y + dy - m.y);
                if (sum < best) { best = sum; bx = o.x + dx; by = o.y + dy; }
            }
        ax = bx;
        ay = by;
        from_target.start(g, all, ax, ay);
    }
    const uint8_t area = g.area_at(ax, ay);

    // The nearest unit first, and the connected piece of ground each one is on.
    for (Mover& m : movers) {
        if (any && from_target.fits(m.x, m.y)) m.far = from_target.distance(m.x, m.y);
        const Islands& land = islands(g, m.body);
        m.land = land.at(m.x, m.y);
        for (int d = 0; d < 8 && !m.land; ++d) m.land = land.at(m.x + kStep[d][0], m.y + kStep[d][1]);
    }
    std::sort(movers.begin(), movers.end(), [&](const Mover& p, const Mover& q) {
        if (p.far != q.far) return p.far < q.far;
        const int pd = far_of(p.x - ax, p.y - ay), qd = far_of(q.x - ax, q.y - ay);
        return pd != qd ? pd < qd : p.index < q.index;
    });

    // Every connected cell by the number of steps from the clicked one, then as
    // the block always was: orthogonal before diagonal, top to bottom.
    const size_t n = (size_t)(g.w * g.h);
    static std::vector<uint16_t> steps, choice, outside;
    choice.clear();
    outside.clear();
    if (any) {
        steps.assign(n, 0xFFFFu);
        choice.push_back((uint16_t)(ay * g.w + ax));
        steps[(size_t)(ay * g.w + ax)] = 0u;
        for (size_t i = 0; i < choice.size(); ++i) {
            const int x = choice[i] % g.w, y = choice[i] / g.w;
            const uint16_t s = steps[choice[i]];
            for (int d = 0; d < 8; ++d) {
                const int nx = x + kStep[d][0], ny = y + kStep[d][1];
                if (!from_target.step_ok(x, y, d) || from_target.corner(x, y, d) ||
                    steps[(size_t)(ny * g.w + nx)] != 0xFFFFu)
                    continue;
                steps[(size_t)(ny * g.w + nx)] = (uint16_t)(s + 1u);
                choice.push_back((uint16_t)(ny * g.w + nx));
            }
        }
        std::sort(choice.begin(), choice.end(), [&](uint16_t p, uint16_t q) {
            if (steps[p] != steps[q]) return steps[p] < steps[q];
            const int px = p % g.w - ax, py = p / g.w - ay, qx = q % g.w - ax, qy = q / g.w - ay;
            const int pm = iabs(px) + iabs(py), qm = iabs(qx) + iabs(qy);
            if (pm != qm) return pm < qm;
            return py != qy ? py < qy : px < qx;
        });
    }

    const auto usable = [&](uint16_t at, const Body& b) {
        const int x = at % g.w, y = at / g.w;
        if (!g.fits(x, y, b)) return false;
        for (int j = 0; j < b.h; ++j)
            for (int i = 0; i < b.w; ++i) {
                if (used[(size_t)((y + j) * g.w + x + i)]) return false;
                bool held = false;   // by a unit or a building; what lies there to be collected does not count
                g.occupants(x + i, y + j, b.layers, [&](uint32_t e) {
                    const int cat = e ? unit_category(e) : 0;
                    held = held || (cat >= 0 && cat <= 0x13 && !in_group(e));
                });
                if (held) return false;
            }
        return true;
    };
    const auto mark = [&](std::vector<uint8_t>& on, const Body& b, int x, int y) {
        for (int j = 0; j < b.h; ++j)
            for (int i = 0; i < b.w; ++i) on[(size_t)((y + j) * g.w + x + i)] = 1u;
    };

    // The places: the widest units choose first, then as the order lists them, so
    // the same click gives the same places wherever the units are by now.
    static std::vector<size_t> turn;
    turn.resize(movers.size());
    for (size_t i = 0; i < turn.size(); ++i) turn[i] = i;
    const auto kind = [](const Body& b) {
        return (uint32_t)(0xFF - b.w * b.h) << 24 | (uint32_t)b.w << 18 | (uint32_t)b.held << 17 |
               (uint32_t)b.terrain << 8 | b.layers;
    };
    std::sort(turn.begin(), turn.end(), [&](size_t p, size_t q) {
        const uint32_t pk = kind(movers[p].body), qk = kind(movers[q].body);
        return pk != qk ? pk < qk : movers[p].index < movers[q].index;
    });
    struct Place { Body body; uint16_t land; int x, y; bool taken; };
    static std::vector<Place> places;
    places.clear();
    size_t next[2] = {0, 0};
    for (size_t t = 0; t < turn.size(); ++t) {
        const Mover& m = movers[turn[t]];
        const Mover* last = t ? &movers[turn[t - 1]] : nullptr;
        // A cell that would not do for the last one of the same kind does not now.
        if (!last || !(last->body == m.body) || last->land != m.land) next[0] = next[1] = 0;
        const Islands& land = islands(g, m.body);
        for (int pass = 0; pass < 2; ++pass) {
            if (pass && outside.empty()) {
                // No room there, or no way in: the open cells closest to it.
                for (size_t at = 0; at < n; ++at) outside.push_back((uint16_t)at);
                const auto away = [&](uint16_t at) {
                    const int dx = 3 * (at % g.w - o.x), dy = 2 * (at / g.w - o.y);
                    return dx * dx + dy * dy;
                };
                std::sort(outside.begin(), outside.end(), [&](uint16_t p, uint16_t q) {
                    return away(p) != away(q) ? away(p) < away(q) : p < q;
                });
            }
            const std::vector<uint16_t>& list = pass ? outside : choice;
            size_t i = next[pass];
            while (i < list.size() && (land.at(list[i] % g.w, list[i] / g.w) != m.land || !usable(list[i], m.body))) ++i;
            next[pass] = i;
            if (i == list.size()) continue;
            places.push_back({m.body, m.land, list[i] % g.w, list[i] / g.w, false});
            mark(used, m.body, places.back().x, places.back().y);
            break;
        }
    }

    // Who gets which. Units close together share one map of the ways.
    constexpr int kWays = 12;
    static Field ways[kWays];
    int known = 0;
    static std::vector<uint8_t> wall, seen;
    static std::vector<uint16_t> queue;
    const auto hand_out = [&](bool keep) {
        for (Place& p : places) p.taken = false;
        for (Mover& m : movers) {
            m.place = -1;
            // The same order again must not shuffle the group.
            for (size_t k = 0; keep && k < places.size() && m.place < 0; ++k)
                if (!places[k].taken && places[k].body == m.body && places[k].x == m.x && places[k].y == m.y) m.place = (int)k;
            if (m.place >= 0) places[(size_t)m.place].taken = true;
        }
        for (size_t i = movers.size(); i-- > 0;) {
            Mover& m = movers[i];
            if (m.place >= 0) continue;
            Field* from = nullptr;
            const uint32_t share = movers.size() > 24 ? 120u : 0u;
            for (int k = 0; k < known && !from; ++k)
                if (ways[k].body == m.body && ways[k].distance(m.x, m.y) <= share) from = &ways[k];
            if (!from) {
                from = &ways[known < kWays ? known++ : (int)(i % kWays)];
                from->start(g, m.body, m.x, m.y);
            }
            uint32_t best = kNone;
            for (size_t k = 0; k < places.size(); ++k) {
                if (places[k].taken || !(places[k].body == m.body) || places[k].land != m.land) continue;
                const uint32_t far = from->distance(places[k].x, places[k].y);
                if (far < best) { best = far; m.place = (int)k; }
            }
            if (m.place >= 0) places[(size_t)m.place].taken = true;
        }
    };
    // They arrive one after the other, the nearest first. Can everyone still get to
    // his place past those who are there?
    const auto all_arrive = [&] {
        wall.assign(n, 0u);
        for (const Mover& m : movers)
            if (m.place >= 0 && places[(size_t)m.place].x == m.x && places[(size_t)m.place].y == m.y) mark(wall, m.body, m.x, m.y);
        for (const Mover& m : movers) {
            if (m.place < 0) continue;
            const Place& to = places[(size_t)m.place];
            if (to.x == m.x && to.y == m.y) continue;
            const Islands& land = islands(g, m.body);
            const auto clear = [&](int x, int y) {
                if (!land.at(x, y)) return false;
                for (int j = 0; j < m.body.h; ++j)
                    for (int i = 0; i < m.body.w; ++i)
                        if (wall[(size_t)((y + j) * g.w + x + i)]) return false;
                return true;
            };
            seen.assign(n, 0u);
            queue.assign(1, (uint16_t)(m.y * g.w + m.x));
            seen[queue[0]] = 1u;
            const size_t goal = (size_t)(to.y * g.w + to.x);
            for (size_t i = 0; i < queue.size() && !seen[goal]; ++i) {
                const int x = queue[i] % g.w, y = queue[i] / g.w;
                for (int d = 0; d < 8; ++d) {
                    const int nx = x + kStep[d][0], ny = y + kStep[d][1];
                    if (!g.inside(nx, ny) || seen[(size_t)(ny * g.w + nx)] || !clear(nx, ny)) continue;
                    if (d >= 4 && (wall[(size_t)(y * g.w + nx)] || wall[(size_t)(ny * g.w + x)])) continue;
                    seen[(size_t)(ny * g.w + nx)] = 1u;
                    queue.push_back((uint16_t)(ny * g.w + nx));
                }
            }
            if (!seen[goal]) return false;
            mark(wall, m.body, to.x, to.y);
        }
        return true;
    };
    const bool small = movers.size() <= 64;
    hand_out(true);
    if (small && !all_arrive()) {
        hand_out(false);
        if (!all_arrive()) return false;
    }
    for (const Mover& m : movers) {
        if (m.place < 0) continue;
        o.cell[m.index][0] = (int16_t)places[(size_t)m.place].x;
        o.cell[m.index][1] = (int16_t)places[(size_t)m.place].y;
    }
    return true;
}

// Works out a cell for every mover of an order. member[i] is 0 for a handle the
// order does not move. False: the order stays as it was before this rule.
inline bool spread(Group& o, const Ground& g, const uint32_t* member) {
    static std::vector<Mover> movers, part;
    static std::vector<uint8_t> state;
    movers.clear();
    for (int i = 0; i < o.count; ++i) {
        o.cell[i][0] = o.cell[i][1] = -1;
        Mover m{i, {}, 0, 0, kNone, 0, -1};
        if (!member[i] || !body_of(member[i], &m.body)) continue;
        m.x = bus_read_u8(member[i] + 0x128u);
        m.y = bus_read_u8(member[i] + 0x129u);
        if (g.inside(m.x, m.y)) movers.push_back(m);
    }
    if (movers.size() < 2 || !g.inside(o.x, o.y)) return true;
    state.assign((size_t)(g.w * g.h), 0u);

    // Together when there is ground near the click that carries them all, else
    // each kind on its own: ships beside the shore, soldiers on it.
    Body all = movers[0].body;
    for (const Mover& m : movers) {
        all.terrain &= m.body.terrain;
        all.layers |= m.body.layers;
        all.held = all.held || m.body.held;
    }
    all.w = all.h = 1;
    static Field probe;
    if (probe.start(g, all, o.x, o.y)) return place(o, g, member, movers, state);
    while (!movers.empty()) {
        const Body kind = movers[0].body;
        const auto other = [&](const Mover& m) { return m.body.terrain != kind.terrain || m.body.layers != kind.layers; };
        part.clear();
        for (const Mover& m : movers)
            if (!other(m)) part.push_back(m);
        movers.erase(std::remove_if(movers.begin(), movers.end(), [&](const Mover& m) { return !other(m); }), movers.end());
        if (!place(o, g, member, part, state)) return false;
    }
    return true;
}

// The cell for mover `index` of the order being carried out, worked out for the
// whole group at its first unit.
enum class Slot { cell, clicked, before };   // before: as it was before this rule
inline Slot slot(uint32_t command, uint32_t list, int32_t count, int32_t index, int x, int y,
                 const uint32_t* member, int* sx, int* sy) {
    static Group o;
    watch();
    const uint32_t now = sim_tick();
    bool same = command == o.command && now == o.tick && o.level == routes().level && count == o.count && index > o.last && x == o.x && y == o.y;
    for (int32_t i = 0; same && i < count; ++i)
        same = o.handle[i] == bus_read_u16(list + 2u * (uint32_t)i);
    if (!same) {
        o.command = command;
        o.tick = now;
        o.level = routes().level;
        o.count = count;
        o.x = x;
        o.y = y;
        for (int32_t i = 0; i < count; ++i) {
            o.handle[i] = bus_read_u16(list + 2u * (uint32_t)i);
            o.cell[i][0] = o.cell[i][1] = -1;
        }
        // An order lasts, so it looks at the ground as it is now.
        for (Islands& i : routes().islands) i.live = false;
        Ground g;
        o.solved = g.load() && spread(o, g, member);
    }
    o.last = index;
    if (!o.solved) return Slot::before;
    if (o.cell[index][0] < 0) return Slot::clicked;
    *sx = o.cell[index][0];
    *sy = o.cell[index][1];
    return Slot::cell;
}

}  // namespace lb_routes
