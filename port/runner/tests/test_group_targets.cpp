// Where a group order sends each unit. The production hook runs up to the
// handoff to the stock game, on the small maps of guest_map.h.
#include "guest_map.h"

static bool old_rule, new_rule;
static Cell proposed;
static void capture() { proposed = {bus_read_u8(g_cpu.R[1] + 4), bus_read_u8(g_cpu.R[1] + 5)}; }
static auto lb_dispatch_original(int, uint32_t) { return &capture; }
extern "C" int lb_smart_move_live() { return old_rule || new_rule; }
extern "C" int lb_find_way_live() { return new_rule; }

#include "group_hook.inc"

static std::vector<Cell> send(Field& f, Cell to, bool with_old, bool with_new) {
    old_rule = with_old;
    new_rule = with_new;
    bus_write_u8(command + 0x30, uint8_t(to.first));
    bus_write_u8(command + 0x31, uint8_t(to.second));
    word(command + 0x1C, uint32_t(f.order.size()));
    for (size_t i = 0; i < f.order.size(); ++i)
        half(handles + 2u * uint32_t(i), uint32_t(f.order[i]) | uint32_t(0x40 + f.order[i]) << 8);
    std::vector<Cell> out;
    for (size_t i = 0; i < f.order.size(); ++i) {
        g_cpu.R[14] = kMoveLoopRet0;
        g_cpu.R[10] = command;
        g_cpu.R[7] = uint32_t(i);
        g_cpu.R[1] = command + 0x2C;
        g_cpu.R[0] = entity_at(f.order[i]);
        proposed = {-1, -1};
        smart_move_factory(kMoveFactory);
        assert(proposed.first >= 0 && proposed.first < f.w && proposed.second >= 0 && proposed.second < f.h);
        out.push_back(proposed);
    }
    return out;
}
static void draw(const Field& f, const char* title, const std::vector<Cell>& to) {
    std::printf("%s\n", title);
    auto copy = f.art;
    for (auto& line : copy)
        for (char& c : line)
            if ((c >= '1' && c <= '9') || (c >= 'a' && c <= 'z' && c != 'i')) c = '.';
    size_t n = 0;
    for (auto [c, at] : f.movers) { (void)at; copy[size_t(to[n].second)][size_t(to[n].first)] = c; ++n; }
    for (auto& line : copy) std::printf("    %s\n", line.c_str());
}

static int blocked(const Field& f, const std::vector<Cell>& to) {
    int n = 0;
    for (Cell c : to) n += int(f.solid.count(c));
    return n;
}
static size_t distinct(const std::vector<Cell>& to) { return std::set<Cell>(to.begin(), to.end()).size(); }

// Puts the units of the order onto cells, as if they had arrived there.
static void stand(Field& f, const std::vector<Cell>& to) {
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < to.size(); ++i) {
            const uint32_t e = entity_at(f.order[i]);
            const Cell c = pass ? to[i] : Cell(bus_read_u8(e + 0x128), bus_read_u8(e + 0x129));
            const uint32_t at = uint32_t(c.second * f.w + c.first), row = grid + 0x84u + 2u * uint32_t(c.second);
            bus_write_u8(layers + at, uint8_t(pass));
            half(layers + 0x4000u + 2u * at, pass ? uint32_t(f.order[i]) | uint32_t(0x40 + f.order[i]) << 8 : 0u);
            half(row, uint32_t(int(bus_read_u16(row)) + (pass ? 1 : -1)));
            if (!pass) continue;
            bus_write_u8(e + 0x128, uint8_t(c.first));
            bus_write_u8(e + 0x129, uint8_t(c.second));
            word(e + 0xEC, uint32_t(c.first * 24) << 12);
            word(e + 0xF0, uint32_t(c.second * 16) << 12);
        }
}
static size_t moved(const std::vector<Cell>& a, const std::vector<Cell>& b) {
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i) n += a[i] != b[i];
    return n;
}

int main(int argc, char**) {
    on_new_map = [] { lb_routes::routes().map = 0; };
    // With an argument the scenes run on the earlier rule, to show the fault.
    const bool fixed = argc == 1;
    auto run = [&](Field& f, Cell to) { return send(f, to, true, fixed); };

    {
        Field f({"............", "............", "............", "......X.....", "............",
                 "............", "............", "............", "..1234567..."});
        const auto to = run(f, f.click);
        draw(f, "Seven units onto open ground", to);
        const auto before = send(f, f.click, true, false);
        check(distinct(to) == 7, "every unit has its own cell");
        check(std::set<Cell>(to.begin(), to.end()) == std::set<Cell>(before.begin(), before.end()),
              "the block has the same shape as before");
        check(to == run(f, f.click), "the same order gives the same cells again");
    }
    {
        Field f({"TTTTTTTTTT", "TTT..TTTTT", "TT.X..TTTT", "TTT..TTTTT", "TTT......T", "TTTT.....T",
                 "TTTTTT...T", "T1234567.T"});
        const auto to = run(f, f.click);
        draw(f, "Seven units into a clearing", to);
        check(blocked(f, to) == 0, "nobody is sent into the trees");
        check(distinct(to) == 7, "every unit has its own cell");
    }
    {
        Field f({"~~~~BBB~~~", "~...BBB..~", "~...BBB..~", "~...X....~", "~WWWW....~", "~........~",
                 "~1234567.~"});
        const auto to = run(f, f.click);
        draw(f, "Seven units beside a building, a wall and water", to);
        check(blocked(f, to) == 0, "nobody is sent into the building, the wall or the water");
        check(distinct(to) == 7, "every unit has its own cell");
    }
    for (bool mirrored : {false, true}) {
        std::vector<std::string> art{"TTTTTTTTTTTTTTTTT", "T.....X.........T", "TTTTTTTTTTTTTTT.T",
                                     "T1234567........T", "TTTTTTTTTTTTTTTTT"};
        if (mirrored) for (auto& line : art) line = std::string(line.rbegin(), line.rend());
        Field f(art);
        const auto to = run(f, f.click);
        draw(f, mirrored ? "The same lane mirrored" : "Seven units into a lane one cell wide", to);
        check(blocked(f, to) == 0, "nobody is sent into the trees");
        std::set<Cell> line;
        for (int n = -3; n <= 3; ++n) line.insert({f.click.first + n, 1});
        check(std::set<Cell>(to.begin(), to.end()) == line, "they line up round the clicked cell");
        bool in_turn = true;
        for (int n = 0; n < 7; ++n) in_turn = in_turn && to[size_t(n)].first == f.click.first + (mirrored ? n - 3 : 3 - n);
        check(in_turn, "the first to arrive walks furthest in, the last stops at the near end");
    }
    {
        Field f({"..........", "...TTTT...", "...TXTT...", "...TTTT...", "..........", "1234567..."});
        f.solid[f.click] = 'T';
        bus_write_u8(terrain + uint32_t(f.click.second * f.w + f.click.first), 1);
        const auto to = run(f, f.click);
        draw(f, "A click on a tree", to);
        check(blocked(f, to) == 0, "nobody is sent into the trees");
        check(distinct(to) == 7, "every unit has its own cell");
    }
    {
        Field f({"X.........", "..........", "TT........", "..........", "123456789."});
        const auto to = run(f, f.click);
        draw(f, "Nine units into the corner of the map", to);
        check(blocked(f, to) == 0, "nobody is sent into the trees");
        check(distinct(to) == 9, "every unit has its own cell");
    }
    {
        Field f({"..........", "...iii....", "...iXi....", "...i.i....", "..........", "12........"});
        const auto to = run(f, f.click);
        draw(f, "Two units between others standing there", to);
        check(blocked(f, to) == 0, "nobody is sent onto a unit that stands there");
        check(distinct(to) == 2, "every unit has its own cell");
    }
    {
        Field f({"...~~~~...", "...~~~~...", "...===X...", "...~~~~...", "12.~~~~..."});
        const auto to = run(f, f.click);
        draw(f, "Two units onto a bridge", to);
        check(blocked(f, to) == 0, "nobody is sent into the water");
        check(std::set<Cell>(to.begin(), to.end()).count(f.click) == 1, "one stands where the player clicked");
    }
    {
        Field f({"~~~~~~~~~~", "~..~~~~X.~", "~..~~~~..~", "~12~~~~..~", "~~~~~~~~~~"});
        const auto to = run(f, {4, 2});
        draw(f, "A click on water", to);
        check(blocked(f, to) == 0 && distinct(to) == 2, "both go to the shore on their side");
    }
    {
        Field f({"TTTTTTTTTT", "TT..TTT..T", "TT..T.X..T", "TT..TTT..T", "TT.......T", "T12345...T"}, wide);
        const auto to = run(f, f.click);
        draw(f, "Five wide units past a gap", to);
        check(blocked(f, to) == 0, "nobody is sent into the trees");
    }
    {
        Field f({"..........", "....TTT...", "....TXT...", "....TTT...", "..........", "1234567..."}, flyer);
        check(send(f, f.click, true, fixed) == send(f, f.click, true, false), "units in the air fly as before");
    }
    {
        Field f({"~~~~~~~~~~", "~~~~~~..~~", "~~~~X~..~~", "~~~~~~~~~~", "~1234567~~"}, ship);
        const auto to = run(f, f.click);
        draw(f, "Seven ships beside an island", to);
        int land = 0;
        for (Cell c : to) land += f.art[size_t(c.second)][size_t(c.first)] == '.';
        check(land == 0, "no ship is sent onto land");
    }
    {
        // The same click again, and again: a group that has arrived stays.
        std::vector<std::string> open(15, std::string(21, '.'));
        open[7][10] = 'X';
        const std::string names = "123456789abcdefghjkl";
        for (int count : {2, 7, 12, 20}) {
            auto art = open;
            for (int n = 0; n < count; ++n) art[size_t(12 + n / 12)][size_t(3 + n % 12)] = names[size_t(n)];
            Field f(art);
            auto to = run(f, f.click);
            size_t shuffled = 0;
            for (int click = 2; click < 8; ++click) {
                stand(f, to);
                word(game_at + 0x8B4, uint32_t(1 + 20 * click));
                const auto next = run(f, f.click);
                shuffled += moved(to, next);
                to = next;
            }
            std::printf("%d units, the same click seven times: %zu moves after the first\n", count, shuffled);
            check(shuffled == 0, "nobody is sent to another place");
            if (count != 7) continue;
            // Two of them were pushed aside: only they move, back into the gaps.
            auto pushed = to;
            pushed[1] = {2, 2};
            pushed[4] = {3, 2};
            stand(f, pushed);
            word(game_at + 0x8B4, 500);
            const auto back = run(f, f.click);
            check(moved(pushed, back) == 2 && std::set<Cell>(back.begin(), back.end()) == std::set<Cell>(to.begin(), to.end()),
                  "only the two that stand aside go back");
        }
    }
    {
        // A lane: whoever stands in it would shut the others out, so they all move up.
        Field f({"TTTTTTTTTT", "T..X.....T", "TTTTTTTT.T", "T.123456.T", "TTTTTTTTTT"});
        auto to = run(f, f.click);
        auto now = to;
        now[0] = {8, 2};
        now[1] = {8, 3};
        stand(f, now);
        word(game_at + 0x8B4, 40);
        const auto next = run(f, f.click);
        draw(f, "A lane with a gap in the line", next);
        check(std::set<Cell>(next.begin(), next.end()) == std::set<Cell>(to.begin(), to.end()) && distinct(next) == 6,
              "the line closes up");
    }
    {
        // A click far inside a wood: the open ground nearest to it.
        std::vector<std::string> art(20, std::string(24, '.'));
        for (int y = 0; y < 16; ++y) for (int x = 4; x < 20; ++x) art[size_t(y)][size_t(x)] = 'T';
        const std::string names = "123456789";
        for (int n = 0; n < 9; ++n) art[19][size_t(5 + n)] = names[size_t(n)];
        Field f(art);
        const auto to = run(f, {12, 8});
        draw(f, "A click deep in a wood", to);
        check(distinct(to) == 9, "every unit has its own cell");
        check(blocked(f, to) == 0, "nobody is sent into the trees");
    }
    {
        // A closed clearing with room for nine, and nobody can get in.
        Field f({"...........", "...TTTTT...", "...T...T...", "...T.X.T...", "...T...T...", "...TTTTT...", "...........",
                 "123456789..", "abcdefgh..."});
        const auto to = run(f, f.click);
        draw(f, "Seventeen units to a clearing without a way in", to);
        int inside = 0;
        for (Cell c : to) inside += c.first > 3 && c.first < 7 && c.second > 1 && c.second < 5;
        check(distinct(to) == 17 && !inside, "they stand round it, each on its own cell");
    }
    {
        // Soldiers and ships together, a click on the water.
        Field f({"...~~~~~~~", "...~~~~~~~", "...~~~X~~~", "...~~~~~~~", "...~~~~~~~", "123~~~~~~~", "456~~~~~~~"});
        for (int n = 0; n < 2; ++n) f.order.push_back(f.put(ship, 6 + n, 6));
        for (int x = 3; x < 10; ++x) for (int y = 0; y < 7; ++y) bus_write_u8(terrain + uint32_t(y * f.w + x), 3);
        const auto to = run(f, {8, 1});
        int wet = 0, dry = 0;
        for (size_t i = 0; i < to.size(); ++i) (i < 6 ? dry : wet) += (to[i].first < 3) == (i < 6);
        check(distinct(to) == 8 && dry == 6 && wet == 2, "soldiers on the shore, ships on the water, no two on one cell");
    }
    {
        // Something to collect on the clicked cell: somebody goes and gets it.
        Field f({"..........", "....o.....", "..........", "123......."});
        const auto to = run(f, {4, 1});
        check(std::set<Cell>(to.begin(), to.end()).count({4, 1}) == 1, "one unit goes to what lies there");
    }
    {
        // A mission's rectangle.
        Field f({"..........", "..........", "....X.....", "..........", "123456789."});
        set_limits(f, 0, 2, 9, 4);
        const auto to = run(f, f.click);
        draw(f, "Nine units at the edge of a mission's rectangle", to);
        int outside = 0;
        for (Cell c : to) outside += c.second < 2;
        check(!outside && distinct(to) == 9, "nobody is sent outside");
    }
    {
        // The wood has a wall as its only gap. It falls, and within the same second
        // the group is sent through.
        Field f({"....X....", ".........", "TTTT.TTTT", ".........", ".123456.."});
        const int gap = f.put(wall, 4, 2);
        const auto shut = run(f, f.click);
        const uint32_t at = uint32_t(2 * f.w + 4), row = grid + 0x84u + 2u * 2u;
        bus_write_u8(entity_at(gap) + 0x227, 0);
        bus_write_u8(layers + at, 0);
        half(layers + 0x4000u + 2u * at, 0);
        half(row, bus_read_u16(row) - 1u);
        word(game_at + 0x8B4, 11);
        word(command + 0x34, 1);
        const auto open = run(f, f.click);
        int before = 0, behind = 0;
        for (Cell c : shut) before += c.second > 2;
        for (Cell c : open) behind += c.second < 2;
        draw(f, "Through a wall that has just fallen", open);
        check(before == 6 && behind == 6, "the new gap counts at once");
    }
    {
        std::vector<std::string> art(40, std::string(64, '.'));
        for (int x = 0; x < 64; ++x) if (x % 7) art[17][size_t(x)] = 'T';
        art[15][32] = 'X';
        Field f(art);
        for (int n = 0; n < 240; ++n) f.order.push_back(f.put(soldier, n % 60, 30 + n / 60));
        const auto to = run(f, f.click);
        std::printf("240 units through a row of trees\n");
        check(blocked(f, to) == 0, "nobody is sent into the trees");
        check(distinct(to) == 240, "every unit has its own cell");
    }
    {
        Field f({"TTTTTTTTTT", "TTT.X.TTTT", "TTTT..TTTT", "T1234567.T"});
        check(distinct(send(f, f.click, false, false)) == 1, "both rules off: the game's own single target");
        const auto stock = send(f, f.click, false, false);
        for (Cell c : stock) assert(c == f.click);
    }
    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
