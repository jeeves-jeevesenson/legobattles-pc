// The way one unit takes. A walker stands in for the stock game: it heads for the
// point the hook leaves it, or for one on the straight line as the cartridge
// picks it (FUN_02056A74), pixel by pixel, and stops where the ground is closed.
#include "guest_map.h"

#include "lb_routes.inc"

struct Walk {
    bool arrived = false;
    int cells = 0;
    std::vector<Cell> path;
};
static Walk walk(Field& f, uint32_t unit, Cell to, bool find_way, void (*changes)(int) = nullptr) {
    Walk out;
    lb_routes::Body body;
    lb_routes::Ground ground;
    assert(lb_routes::body_of(unit, &body) && ground.load());
    // Positions as the game keeps them: 1/4096 of a pixel.
    int64_t px = bus_read_u32(unit + 0xEC), py = bus_read_u32(unit + 0xF0);
    Cell at{bus_read_u8(unit + 0x128), bus_read_u8(unit + 0x129)};
    out.path.push_back(at);
    for (int tick = 1; tick < 4000 && at != to; ++tick) {
        word(game_at + 0x8B4, uint32_t(tick));
        if (changes) changes(tick);
        int dx = to.first - at.first, dy = to.second - at.second, nx = 0, ny = 0;
        if (find_way && lb_routes::steer(unit, to.first, to.second, &nx, &ny)) {
            dx = nx - at.first;
            dy = ny - at.second;
            assert(std::max(std::abs(dx), std::abs(dy)) < 8);
            // Seen in the running game: sent to its own cell, a unit stands still
            // where it is, also when that is not the middle, and asks for ever.
            if (!dx && !dy) return out;
        }
        const int far = std::max(std::abs(dx), std::abs(dy));
        const int scale = far >= 64 ? 0x143 : far >= 32 ? 0x28A : far >= 16 ? 0x529 : far >= 8 ? 0xAAB : 0x1000;
        const int64_t gx = int64_t(at.first + ((dx * scale) >> 12)) * 24 * 4096;
        const int64_t gy = int64_t(at.second + ((dy * scale) >> 12)) * 16 * 4096;
        const double length = std::hypot(double(gx - px), double(gy - py)), step = std::min(2.0 * 4096, length);
        const int64_t qx = length > 0 ? px + int64_t(double(gx - px) / length * step) : px;
        const int64_t qy = length > 0 ? py + int64_t(double(gy - py) / length * step) : py;
        Cell next{int((qx + 12 * 4096) / (24 * 4096)), int((qy + 8 * 4096) / (16 * 4096))};
        px = qx;
        py = qy;
        if (next != at && !ground.fits(next.first, next.second, body)) {
            // Blocked. Between two closed corners that touch, the cartridge's planner
            // takes it from cell to cell. Anywhere else the point was a wrong one.
            const bool between = find_way && std::abs(dx) == 1 && std::abs(dy) == 1 && ground.fits(at.first + dx, at.second + dy, body) &&
                                 !ground.fits(at.first + dx, at.second, body) && !ground.fits(at.first, at.second + dy, body);
            if (!between) return out;
            next = {at.first + dx, at.second + dy};
            px = int64_t(next.first) * 24 * 4096;
            py = int64_t(next.second) * 16 * 4096;
        }
        word(unit + 0xEC, uint32_t(px));
        word(unit + 0xF0, uint32_t(py));
        if (next != at) {
            at = next;
            bus_write_u8(unit + 0x128, uint8_t(at.first));
            bus_write_u8(unit + 0x129, uint8_t(at.second));
            out.path.push_back(at);
            ++out.cells;
        }
    }
    out.arrived = at == to;
    (void)f;
    return out;
}
static void draw(const Field& f, const char* title, const Walk& w) {
    auto copy = f.art;
    for (Cell c : w.path) copy[size_t(c.second)][size_t(c.first)] = '*';
    std::printf("%s: %d cells%s\n", title, w.cells, w.arrived ? "" : ", never arrives");
    for (auto& line : copy) std::printf("    %s\n", line.c_str());
}

int main(int argc, char**) {
    on_new_map = [] { lb_routes::routes().map = 0; };
    const bool find_way = argc == 1;   // with an argument: the straight line, to show the fault
    const std::vector<std::string> hallway{
        "TTTTTTTTTTT", "T.......X.T", "T....TTTTTT", "T....T....T", "T....T....T", "T....T....T", "T....T....T",
        "T....T....T", "T....T....T", "T....T....T", "T....T....T", "T.......1.T", "TTTTTTTTTTT"};
    for (bool mirrored : {false, true}) {
        auto art = hallway;
        if (mirrored) for (auto& line : art) line = std::string(line.rbegin(), line.rend());
        Field f(art);
        const Walk w = walk(f, entity_at(f.order[0]), f.click, find_way);
        draw(f, mirrored ? "The hallway mirrored" : "The owner's hallway: right lane closed, left lane open", w);
        int inside = 0;
        for (Cell c : w.path) inside += c.second > 2 && c.second < 11 && (mirrored ? c.first < 5 : c.first > 5);
        check(w.arrived, "the unit arrives");
        check(inside == 0, "it never enters the closed lane");
        check(w.cells <= 18, "it takes the short way");
    }
    {
        auto art = hallway;
        for (int y = 2; y < 3; ++y) art[size_t(y)] = "T....T....T";   // the right lane is open as well
        Field f(art);
        int nx = 0, ny = 0;
        check(!lb_routes::steer(entity_at(f.order[0]), f.click.first, f.click.second, &nx, &ny),
              "an open straight line stays the game's own");
    }
    {
        Field f({"..........", "...TTT....", ".1.TTT..X.", "...TTT....", "..........", ".........."});
        const Walk w = walk(f, entity_at(f.order[0]), f.click, find_way);
        draw(f, "Round a small wood", w);
        check(w.arrived && w.cells <= 9, "it goes round without stopping");
    }
    {
        Field f({"..........", "...WWW....", ".1.WWW..X.", "...WWW....", "..........", ".........."}, wide);
        const Walk w = walk(f, entity_at(f.order[0]), {7, 3}, find_way);
        draw(f, "A wide unit round a wall", w);
        check(w.arrived, "it arrives");
    }
    {
        Field f({"..........", "......BBB.", ".1....BBB.", "......BBB.", ".........."});
        const Walk w = walk(f, entity_at(f.order[0]), {7, 2}, find_way);
        check(w.path.back().first == 5, "a building as the target is walked up to");
    }
    {
        Field f({"TTTTTTTTTT", "T1..TT.X.T", "TTTTTTTTTT"});
        int nx = 0, ny = 0;
        check(!lb_routes::steer(entity_at(f.order[0]), f.click.first, f.click.second, &nx, &ny),
              "without any way it is left to the game");
    }
    {
        Field f({"..........", "..TTTT....", ".1TTTT.X..", "..TTTT....", ".........."}, flyer);
        int nx = 0, ny = 0;
        check(!lb_routes::steer(entity_at(f.order[0]), f.click.first, f.click.second, &nx, &ny),
              "a unit in the air flies straight");
    }
    {
        // Two gaps in a wood, somebody in the nearer one.
        const std::vector<std::string> gaps{"....................", "..........X.........", "TTTTTT.TTTTTTTTT.TTT",
                                            "TTTTTTiTTTTTTTTT.TTT", "TTTTTT.TTTTTTTTT.TTT", "..........1.........",
                                            "...................."};
        const auto through = [](const Walk& w) {
            for (Cell c : w.path) if (c.second == 3) return c.first;
            return -1;
        };
        for (bool walks : {false, true}) {
            Field f(gaps);
            set_walking(0, walks);
            const Walk w = walk(f, entity_at(f.order[0]), f.click, find_way, walks ? +[](int) {
                const uint32_t x = entity_at(0) + 0xEC;   // it does move
                word(x, bus_read_u32(x) ^ 1u);
            } : nullptr);
            draw(f, walks ? "Somebody walks through the nearer gap" : "Somebody stands in the nearer gap", w);
            check(w.arrived && through(w) == 6, "the nearer gap it is, whoever is in it: the game sees to him");
        }
    }
    {
        // Open ground with people standing about, from every place to every other:
        // each step stays the cartridge's own.
        std::vector<std::string> art(40, std::string(80, '.'));
        for (int i = 0; i < 60; ++i) art[size_t((i * 23 + 5) % 40)][size_t((i * 37 + 11) % 80)] = 'i';
        art[0][0] = '1';
        Field f(art);
        const uint32_t unit = entity_at(f.order[0]);
        int asked = 0, changed = 0;
        for (int from = 0; from < 3200; from += 7)
            for (int to = 3; to < 3200; to += 61) {
                const int x = from % 80, y = from / 80;
                bus_write_u8(unit + 0x128, uint8_t(x));
                bus_write_u8(unit + 0x129, uint8_t(y));
                word(unit + 0xEC, uint32_t(x * 24) << 12);
                word(unit + 0xF0, uint32_t(y * 16) << 12);
                int nx = 0, ny = 0;
                ++asked;
                changed += lb_routes::steer(unit, to % 80, to / 80, &nx, &ny);
            }
        std::printf("Open ground with 60 people on it: %d of %d steps changed\n", changed, asked);
        check(!changed, "open ground is left to the game");
    }
    {
        // A bay below a gap with somebody in it. The straight line through the gap is
        // open, but the cartridge's near point beside it is not.
        std::vector<std::string> art(40, std::string(40, '.'));
        art[20] = std::string(40, 'W');
        art[20][20] = 'i';
        art[20][10] = '.';
        for (size_t y = 21; y <= 32; ++y) art[y][15] = art[y][21] = 'W';
        for (size_t x = 21; x < 40; ++x) art[33][x] = 'W';
        int never = 0, longest = 0;
        for (int tx = 18; tx <= 30; ++tx)
            for (int ty = 2; ty <= 16; ty += 2)
                for (int fx = 16; fx <= 20; ++fx) {
                    auto a = art;
                    a[32][size_t(fx)] = '1';
                    a[size_t(ty)][size_t(tx)] = 'X';
                    Field f(a);
                    const Walk w = walk(f, entity_at(f.order[0]), f.click, find_way);
                    never += !w.arrived;
                    longest = std::max(longest, w.cells);
                }
        std::printf("Out of a bay with somebody in its gap: %d never arrive, the longest way %d cells\n", never, longest);
        check(!never, "nobody walks to and fro in the bay");
    }
    {
        // A row of people on an open line, and a tree on the cartridge's near point
        // beside it: a point behind them, not the man in front.
        std::vector<std::string> art(20, std::string(40, '.'));
        art[10][10] = '1';
        art[9][30] = 'X';
        art[9][16] = 'T';
        for (size_t x = 11; x <= 17; ++x) art[10][x] = 'i';
        Field f(art);
        int nx = 0, ny = 0;
        const bool told = lb_routes::steer(entity_at(f.order[0]), f.click.first, f.click.second, &nx, &ny);
        check(told == find_way && (!told || nx >= 16), "a point behind a row of people");
    }
    {
        // A wood far ahead on open ground. Until it is close the unit keeps to the
        // straight line, not east first and then across.
        double most = 0;
        int never = 0;
        for (const Cell& from : {Cell(1, 1), Cell(1, 20), Cell(1, 38), Cell(40, 1), Cell(78, 5), Cell(78, 38), Cell(30, 38)}) {
            std::vector<std::string> art(40, std::string(80, '.'));
            for (size_t y = 17; y < 22; ++y) for (size_t x = 38; x < 41; ++x) art[y][x] = 'T';
            art[size_t(from.second)][size_t(from.first)] = '1';
            const Cell to{39 + (39 - from.first) / 8, 19 + (19 - from.second) / 5};   // behind it
            art[size_t(to.second)][size_t(to.first)] = 'X';
            Field f(art);
            const Walk w = walk(f, entity_at(f.order[0]), f.click, find_way);
            never += !w.arrived;
            const double lx = to.first - from.first, ly = to.second - from.second;
            for (Cell c : w.path) {
                if (std::max(std::abs(c.first - 39), std::abs(c.second - 19)) < 10) break;
                most = std::max(most, std::abs((c.first - from.first) * ly - (c.second - from.second) * lx) / std::hypot(lx, ly));
            }
        }
        std::printf("Round a wood far ahead: at most %.1f cells beside the straight line\n", most);
        check(!never && most < 3.0, "the unit keeps to the straight line until it is there");
    }
    {
        // Somebody on an open line is the game's own business, in a passage as well.
        Field f({"...........", ".....X.....", "TTTTT.TT.TT", "TTTTTiTT.TT", "TTTTT.TT.TT", ".....1.....", "..........."});
        int nx = 0, ny = 0;
        check(!lb_routes::steer(entity_at(f.order[0]), f.click.first, f.click.second, &nx, &ny),
              "somebody in the passage straight ahead is left to the game");
        Field g({"...........", ".....X.....", "...........", "....iii....", "...........", ".....1.....", "..........."});
        check(!lb_routes::steer(entity_at(g.order[0]), g.click.first, g.click.second, &nx, &ny),
              "units on open ground are left to the game");
    }
    {
        // A mission holds its units inside a rectangle. Outside it the way is shorter.
        const std::vector<std::string> art{"................", "................", ".......TT.......", ".......TT.......",
                                           "...1...TT...X...", ".......TT.......", ".......TT.......", ".......TT.......",
                                           ".......TT.......", "................", "................"};
        Field f(art);
        set_limits(f, 1, 2, 14, 9);
        const Walk w = walk(f, entity_at(f.order[0]), f.click, find_way);
        draw(f, "The way over the top is outside the mission's rectangle (rows 2 to 9)", w);
        int outside = 0;
        for (Cell c : w.path) outside += c.second < 2 || c.second > 9;
        check(w.arrived && !outside, "the unit stays inside");
        Field h(art);
        set_limits(h, 1, 3, 14, 8);
        int nx = 0, ny = 0;
        check(!lb_routes::steer(entity_at(h.order[0]), h.click.first, h.click.second, &nx, &ny),
              "without a way inside it is left to the game");
    }
    {
        // Two woods that touch at their corners, as the game's own planner passes them.
        std::vector<std::string> art(16, std::string(40, '.'));
        for (int x = 0; x < 20; ++x) art[size_t(7)][size_t(x)] = 'T';
        for (int x = 20; x < 40; ++x) art[size_t(8)][size_t(x)] = 'T';
        art[5][18] = '1';
        art[11][23] = 'X';
        Field f(art);
        const Walk w = walk(f, entity_at(f.order[0]), f.click, find_way);
        std::printf("Between two woods that touch at a corner: %d cells\n", w.cells);
        check(w.arrived && w.cells < 14, "the unit goes through between them");
    }
    {
        // An attack order on a tree inside a wood fells its way in.
        Field f({"TTTTTTTTTTTT", "TTTTTTTTTTTT", "TTTTTTTTT...", "TTTTTTTTT...", ".TTTTTTTT...", "1TTTTTTTT...", ".TTTTTTTT...", "............"});
        const uint32_t unit = entity_at(f.order[0]), order = unit + 0x300u;
        int nx = 0, ny = 0;
        const bool moves = lb_routes::steer(unit, 7, 5, &nx, &ny);
        word(unit + 0xF8, order);
        word(order, 0x02149838u);
        check(moves == find_way && !lb_routes::steer(unit, 7, 5, &nx, &ny), "an attack on a tree keeps its line");
        word(order + 0x20, 1);
        check(lb_routes::steer(unit, 7, 5, &nx, &ny), "an attack on somebody goes round");
    }
    {
        // A ranged unit shoots across a river, and goes round when that is too far.
        for (int range : {5, 3}) {
            Field f({"..........................", "1.........................", "~~~~~~~~~~~~~~~~~~~~~~~=~~", "~~~~~~~~~~~~~~~~~~~~~~~=~~",
                     "~~~~~~~~~~~~~~~~~~~~~~~=~~", "i.........................", ".........................."});
            const uint32_t unit = entity_at(f.order[0]), order = unit + 0x300u;
            bus_write_u8(bus_read_u32(bus_read_u32(unit + 0x160) + 8) + 0x6F, uint8_t(range));
            word(unit + 0xF8, order);
            word(order, 0x02149838u);
            word(order + 0x20, 1);
            half(order + 0x2C, uint32_t(bus_read_u8(entity_at(f.order[0] - 1) + 0xDC)) | uint32_t(bus_read_u8(entity_at(f.order[0] - 1) + 0xDD)) << 8);
            const Cell other{bus_read_u8(entity_at(f.order[0] - 1) + 0x128), bus_read_u8(entity_at(f.order[0] - 1) + 0x129)};
            assert(other == Cell(0, 5));
            int nx = 0, ny = 0;
            const bool round = lb_routes::steer(unit, 0, 5, &nx, &ny);
            check(round == (range == 3), range == 5 ? "a ranged unit shoots across the water" : "out of range it takes the bridge");
        }
    }
    {
        Field f({"..........", "TTTGTTTT..", "...1......", ".........."});
        const Walk w = walk(f, entity_at(f.order[0]), {3, 0}, find_way);
        draw(f, "A gate that is shut", w);
        check(w.arrived, "the unit goes round it");
    }
    {
        // The way closes behind the plan: a building on it, then a bridge that falls.
        static Field* now;
        Field f({"....................", "....................", "TTT.TTTTTTTTTTTTT.TT", "..........1.........",
                 "...................."});
        now = &f;
        const Walk w = walk(f, entity_at(f.order[0]), {8, 0}, find_way, [](int tick) {
            if (tick == 12) { now->put(building, 3, 2); }
        });
        draw(f, "A building goes up in the nearer gap", w);
        check(w.arrived, "the unit turns to the other one");
        Field g({"....................", "~~~=~~~~~~~~~~~=~~~~", "..........1.........", "...................."});
        const Walk v = walk(g, entity_at(g.order[0]), {7, 0}, find_way, [](int tick) {
            if (tick == 12) bus_write_u8(terrain + 20u + 3u, 3);
        });
        draw(g, "The nearer bridge falls", v);
        check(v.arrived, "the unit turns to the other one");
    }
    {
        // Another level in the same memory, a moment after the last one.
        std::vector<std::string> left(12, std::string(16, '.')), right = left;
        for (int x = 0; x < 16; ++x) left[5][size_t(x)] = right[5][size_t(x)] = 'T';
        left[5][1] = '.';
        right[5][14] = '.';
        left[8][8] = right[8][8] = '1';
        int ax = 0, ay = 0, bx = 0, by = 0;
        {
            Field a(left);
            word(game_at + 0x8B4, 5000);
            lb_routes::steer(entity_at(a.order[0]), 8, 1, &ax, &ay);
        }
        {
            Field b(right);
            for (uint32_t tick : {1u, 5010u}) {
                word(game_at + 0x8B4, tick);
                lb_routes::watch();
            }
            lb_routes::steer(entity_at(b.order[0]), 8, 1, &bx, &by);
        }
        check(ax < 8 && bx > 8, "a new level does not use the last one's ways");
    }
    {
        // Two hundred units, each with its own target, on the largest map: what one
        // step of the game may cost, and that everybody still gets round.
        std::vector<std::string> art(128, std::string(128, '.'));
        for (int y = 8; y < 120; y += 8)
            for (int x = 0; x < 128; ++x) if ((x + y) % 40 > 3) art[size_t(y)][size_t(x)] = 'T';
        Field f(art);
        std::vector<int> crowd;
        std::vector<Cell> to;
        for (int n = 0; n < 200; ++n) {
            crowd.push_back(f.put(soldier, 10 + n % 50, 121 + n / 50));
            to.push_back({(n * 37) % 128, 1 + (n * 13) % 100});
            if (art[size_t(to.back().second)][size_t(to.back().first)] == 'T') ++to.back().second;
        }
        uint32_t most = 0;
        double slowest = 0;
        std::set<int> told;
        for (int tick = 1; tick <= 240; ++tick) {
            word(game_at + 0x8B4, uint32_t(tick));
            const uint32_t before = lb_routes::settled();
            const auto begin = std::chrono::steady_clock::now();
            for (int n = tick % 8; n < 200; n += tick == 1 ? 1 : 8) {
                int nx = -1, ny = -1;
                if (lb_routes::steer(entity_at(crowd[size_t(n)]), to[size_t(n)].first, to[size_t(n)].second, &nx, &ny)) told.insert(n);
            }
            slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
            most = std::max(most, lb_routes::settled() - before);
        }
        std::printf("200 units, 200 targets: at most %u cells worked out in a step, %.1f ms; %zu units shown a way\n",
                    most, slowest, told.size());
        check(most <= lb_routes::kEnough + 2u * 128u * 128u, "a step's work has a limit");
        check(told.size() > 150, "nearly everyone is shown a way within eight seconds");
    }
    if (find_way) {
        // Maps at random, with units of three sizes: whenever there is a way the
        // unit arrives, and it is never stopped by closed ground.
        uint32_t seed = 20261230u;
        const auto next = [&] { seed = seed * 1664525u + 1013904223u; return int(seed >> 16); };
        const Kind huge{5, 1, 0, 1, 0, 1, 0, 0, 4};   // 2 x 3 cells
        // Every other one starts between two cells, as after a push or a fight. On
        // every third map people stand about who never move. The walker passes them,
        // so what is asked here is that nobody is sent to and fro because of them.
        int ways = 0, arrived = 0, detours = 0;
        for (int round = 0; round < 6000; ++round) {
            const int w = 12 + next() % 24, h = 10 + next() % 20, dense = 5 + next() % 30;
            std::vector<std::string> art(size_t(h), std::string(size_t(w), '.'));
            for (auto& line : art)
                for (char& c : line)
                    if (next() % 100 < dense) c = "TT~BW^"[next() % 6];
                    else if (round % 7 < 3 && next() % 100 < 12) c = 'i';
            const Cell from{next() % (w - 2), next() % (h - 3)}, to{next() % (w - 2), next() % (h - 3)};
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 2; ++x)
                    art[size_t(from.second + y)][size_t(from.first + x)] = art[size_t(to.second + y)][size_t(to.first + x)] = '.';
            art[size_t(from.second)][size_t(from.first)] = '1';
            Field f(art, round % 3 == 0 ? soldier : round % 3 == 1 ? wide : huge);
            const uint32_t unit = entity_at(f.order[0]);
            lb_routes::Body body;
            lb_routes::Ground ground;
            lb_routes::body_of(unit, &body);
            ground.load();
            static lb_routes::Field way;
            way.start(ground, body, to.first, to.second);
            if (from == to || way.distance(from.first, from.second) == lb_routes::kNone) continue;
            if (round / 3 % 2) {
                word(unit + 0xEC, uint32_t(from.first * 24 * 4096 + std::max(-from.first * 24, next() % 23 - 11) * 4096));
                word(unit + 0xF0, uint32_t(from.second * 16 * 4096 + std::max(-from.second * 16, next() % 15 - 7) * 4096));
            }
            ++ways;
            const unsigned before = lb_routes::routes().detours;
            const Walk went = walk(f, unit, to, true);
            detours += lb_routes::routes().detours != before;
            arrived += went.arrived;
            if (!went.arrived && ways - arrived <= 2) draw(f, "Stopped on the way", went);
        }
        std::printf("Random maps: %d with a way, %d of them round something, %d arrived\n", ways, detours, arrived);
        check(ways > 500 && detours > 200 && arrived == ways, "every unit that can arrive does");
    }
    {
        // A crowd on the largest map: the cost of the searches, and the same
        // answers from a cold cache.
        std::vector<std::string> art(128, std::string(128, '.'));
        for (int y = 8; y < 120; y += 8)
            for (int x = 0; x < 128; ++x) if ((x + y) % 40 > 3) art[size_t(y)][size_t(x)] = 'T';
        Field f(art);
        std::vector<int> crowd;
        for (int n = 0; n < 100; ++n) crowd.push_back(f.put(soldier, 10 + n % 50, 121 + n / 50));
        std::vector<Cell> first;
        for (int round = 0; round < 2; ++round) {
            word(game_at + 0x8B4, round ? 0u : 100u);
            lb_routes::routes().searches = 0;
            const auto begin = std::chrono::steady_clock::now();
            std::vector<Cell> now;
            for (int n = 0; n < 100; ++n) {
                int nx = -1, ny = -1;
                lb_routes::steer(entity_at(crowd[size_t(n)]), 60 + n % 10, 2 + n / 10, &nx, &ny);
                now.push_back({nx, ny});
            }
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            std::printf("100 units, 100 targets across a 128 x 128 map: %.1f ms, %u searches\n", ms, lb_routes::routes().searches);
            check(lb_routes::routes().searches <= 5, "a group shares its searches");
            if (round) check(now == first, "a cold cache gives the same points");
            first = now;
        }
    }
    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
