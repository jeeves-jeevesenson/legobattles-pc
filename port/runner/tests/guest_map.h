// A small map drawn as text, in the guest memory layout the movement hooks read.
// Synthetic data only.
//
//   .  open ground      T  trees        ~  water        ^  mountain
//   B  building         W  wall         i  a unit that is not in the order
//   =  finished bridge over water       1-9, a-z  the units of the order
//   X  the clicked cell on open ground      G  a gate
//   o  something to collect
#pragma once
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Cell = std::pair<int, int>;
constexpr uint32_t ram = 0x02000000u, ram_size = 0x400000u;
static std::vector<uint8_t> memory(ram_size);
static struct {
    uint32_t R[16];
} g_cpu;

static bool guest_ptr(uint32_t a) { return a >= ram && a < ram + ram_size; }
static uint8_t bus_read_u8(uint32_t a) {
    if (!guest_ptr(a)) { std::fprintf(stderr, "read outside main memory: %08X\n", a); std::abort(); }
    return memory[a - ram];
}
static uint16_t bus_read_u16(uint32_t a) {
    return static_cast<uint16_t>(bus_read_u8(a) | (bus_read_u8(a + 1) << 8));
}
static uint32_t bus_read_u32(uint32_t a) {
    return bus_read_u16(a) | (static_cast<uint32_t>(bus_read_u16(a + 2)) << 16);
}
static void bus_write_u8(uint32_t a, uint8_t value) {
    assert(guest_ptr(a));
    memory[a - ram] = value;
}
static void half(uint32_t a, uint32_t v) { bus_write_u8(a, uint8_t(v)); bus_write_u8(a + 1, uint8_t(v >> 8)); }
static void word(uint32_t a, uint32_t v) { half(a, v); half(a + 2, v >> 16); }

constexpr uint32_t map_at = 0x02200000u, terrain = 0x02210000u, areas = 0x02220000u,
                   grid = 0x02230000u, occupied = 0x02240000u, layers = 0x02250000u,
                   rows = 0x02270000u, pool = 0x02271000u, pool_list = 0x02272000u,
                   units = 0x02280000u, records = 0x02300000u, command = 0x02310000u,
                   handles = 0x02311000u, game_at = 0x02312000u;
static uint32_t entity_at(int slot) { return units + uint32_t(slot) * 0x400u; }
static uint32_t entity_of_handle(uint32_t h) {
    const uint32_t slot = h & 0xFFu;
    if (slot >= bus_read_u32(pool + 0xCu)) return 0u;
    const uint32_t e = bus_read_u32(pool_list + 4u * slot);
    return e && bus_read_u8(e + 0xDDu) == (h >> 8) ? e : 0u;
}

struct Kind { int category, foot, trees, stone, water, ground, air, bridge, print; };
constexpr Kind soldier{0, 1, 0, 1, 0, 1, 0, 0, 1}, wide{4, 1, 0, 1, 0, 1, 0, 0, 2},
    flyer{5, 1, 1, 1, 1, 0, 1, 0, 1}, ship{6, 0, 0, 0, 1, 1, 0, 0, 1},
    building{7, 0, 0, 0, 0, 1, 0, 0, 1}, wall{0x13, 0, 0, 0, 0, 1, 0, 0, 1},
    deck{0x11, 0, 0, 0, 0, 0, 0, 1, 1}, gate{0x12, 0, 0, 0, 0, 1, 0, 0, 1},
    collectable{0x20, 0, 0, 0, 0, 1, 0, 0, 1};   // of no unit or building category

static void (*on_new_map)() = nullptr;   // the tests put many maps into one tick
struct Field {
    int w = 0, h = 0, next = 0;
    std::vector<std::string> art;
    std::map<char, Cell> movers;
    std::vector<int> order;
    std::map<Cell, char> solid;
    Cell click{-1, -1};

    static uint32_t record(const Kind& k) {
        const uint32_t r = records + uint32_t(k.category) * 0x200u + uint32_t(k.print) * 0x80u;
        bus_write_u8(r + 0x15, 1);
        bus_write_u8(r + 0x16, uint8_t(k.foot));
        bus_write_u8(r + 0x17, uint8_t(k.stone));
        bus_write_u8(r + 0x18, uint8_t(k.water));
        bus_write_u8(r + 0x19, uint8_t(k.trees));
        bus_write_u8(r + 0x1A, uint8_t(k.ground));
        bus_write_u8(r + 0x1B, uint8_t(k.air));
        bus_write_u8(r + 0x1C, uint8_t(k.bridge));
        bus_write_u8(r + 0x1D, uint8_t(k.print));
        bus_write_u8(r + 0x53, 0xA1);
        bus_write_u8(r + 0x5C, uint8_t(k.category));
        bus_write_u8(r + 0x79, 0xA2);
        const uint32_t holder = r + 0x7000u;
        word(holder + 4, r);
        word(holder + 8, r);
        return holder;
    }
    int put(const Kind& k, int x, int y) {
        const int slot = next++;
        const uint32_t e = entity_at(slot), holder = record(k);
        word(pool_list + 4u * uint32_t(slot), e);
        word(pool + 0xC, uint32_t(next));
        bus_write_u8(e + 0xDC, uint8_t(slot));
        bus_write_u8(e + 0xDD, uint8_t(0x40 + slot));
        bus_write_u8(e + 0x227, 1);
        word(e + 0xE0, holder);
        word(e + 0x160, holder);
        bus_write_u8(e + 0x128, uint8_t(x));
        bus_write_u8(e + 0x129, uint8_t(y));
        word(e + 0xEC, uint32_t(x * 24) << 12);
        word(e + 0xF0, uint32_t(y * 16) << 12);
        const int layer = k.ground ? 0 : k.air ? 1 : 2;
        const uint32_t at = uint32_t(y * w + x), L = layers + 0x8000u * uint32_t(layer);
        bus_write_u8(L + at, 1);
        half(L + 0x4000u + 2u * at, uint32_t(slot) | uint32_t(0x40 + slot) << 8);
        bus_write_u8(occupied + at, uint8_t(bus_read_u8(occupied + at) | 1u << layer));
        half(grid + 0x84u + 2u * uint32_t(y), bus_read_u16(grid + 0x84u + 2u * uint32_t(y)) + 1u);
        return slot;
    }
    Field(std::vector<std::string> a, const Kind& kind = soldier) : art(std::move(a)) {
        std::fill(memory.begin(), memory.end(), uint8_t(0));
        h = int(art.size());
        w = int(art[0].size());
        word(0x02156CB0u, map_at);
        word(0x021553D8u, game_at);
        word(game_at + 0x8B4, 1);
        bus_write_u8(map_at + 0x14, uint8_t(w));
        bus_write_u8(map_at + 0x15, uint8_t(h));
        word(map_at + 0x2E8, terrain);
        word(map_at + 0x2EC, areas);
        word(0x02155224u, grid);
        word(0x02155028u, pool);
        word(pool + 8, pool_list);
        word(0x0207E188u, rows);
        word(0x0207E404u, 0x02128010u);
        word(0x0207E42Cu, 0x02128018u);
        for (int n = 0; n < 8; ++n) bus_write_u8(0x02128010u + uint32_t(n), uint8_t(n));
        for (int n = 0; n < 3; ++n) {
            const uint32_t L = grid + 0x24u * uint32_t(n), object = grid + 0x800u + 0x10u * uint32_t(n);
            bus_write_u8(0x02128018u + uint32_t(n), 3);
            bus_write_u8(L, uint8_t(n));
            word(L + 4, object);
            word(object + 4, layers + 0x8000u * uint32_t(n));
            word(L + 0x10, layers + 0x8000u * uint32_t(n) + 0x4000u);
        }
        word(grid + 0x70, occupied);
        for (int y = 0; y < h; ++y) half(rows + 2u * uint32_t(y), uint32_t(y * w));
        std::map<char, Cell> found;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const char c = art[size_t(y)][size_t(x)];
                const uint32_t at = uint32_t(y * w + x);
                bus_write_u8(terrain + at, c == 'T' ? 1 : c == '~' ? 3 : c == '=' ? 2 : c == '^' ? 5 : 0);
                bus_write_u8(areas + at, c == '~' ? 9 : c == '^' ? 8 : 1);
                if (std::strchr("T~^BWG", c)) solid[{x, y}] = c;
                if (c == 'X') click = {x, y};
                if (c == 'B') put(building, x, y);
                if (c == 'W') put(wall, x, y);
                if (c == 'G') put(gate, x, y);
                if (c == 'o') put(collectable, x, y);
                if (c == 'i') { put(soldier, x, y); solid[{x, y}] = c; }
                if (c == '=') put(deck, x, y);
                if ((c >= '1' && c <= '9') || (c >= 'a' && c <= 'z' && c != 'i' && c != 'o')) found[c] = {x, y};
            }
        for (auto [c, at] : found) {
            order.push_back(put(kind, at.first, at.second));
            movers[c] = at;
        }
        word(command + 0x18, handles);
        if (on_new_map) on_new_map();
    }
};

// Gives a unit an order with a move in it, or takes it away: a unit without one
// stands still.
static void set_walking(int slot, bool on) {
    const uint32_t e = entity_at(slot), order = e + 0x300u, action = e + 0x340u;
    word(e + 0xF8, on ? order : 0u);
    word(order + 12, action);
    word(action + 12, 8);
}
// The rectangle a mission keeps its units in; every unit is held by it.
static void set_limits(const Field& f, int x0, int y0, int x1, int y1) {
    constexpr uint32_t pointer = 0x02152034u, view = 0x02313000u;
    word(0x0205C250u, pointer);
    word(pointer, view);
    bus_write_u8(view + 0x154, uint8_t(x0));
    bus_write_u8(view + 0x155, uint8_t(y0));
    bus_write_u8(view + 0x15C, uint8_t(x1));
    bus_write_u8(view + 0x15D, uint8_t(y1));
    for (int slot = 0; slot < f.next; ++slot) bus_write_u8(entity_at(slot) + 0x159, 1);
}

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("  %-5s %s\n", ok ? "ok" : "FAIL", what);
    failures += !ok;
}
