// Exercise the production move hook up to the handoff to the stock game.
// Synthetic memory only. Occupancy is scored independently of the area map.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <set>
#include <utility>
#include <vector>

using Cell = std::pair<int, int>;
constexpr uint32_t map_base = 0x1000, areas = 0x2000, command = 0x3000, handles = 0x3100;
constexpr int width = 16;
static uint8_t memory[0x8000];
static bool enabled;
static Cell proposed;
static struct {
    uint32_t R[16];
} g_cpu;

static bool guest_ptr(uint32_t a) { return a && a < sizeof memory; }
static uint8_t bus_read_u8(uint32_t a) {
    assert(guest_ptr(a));
    return memory[a];
}
static uint16_t bus_read_u16(uint32_t a) {
    return bus_read_u8(a) | (bus_read_u8(a + 1) << 8);
}
static uint32_t bus_read_u32(uint32_t a) {
    if (a == 0x02156CB0u) return map_base;
    return bus_read_u16(a) | (uint32_t(bus_read_u16(a + 2)) << 16);
}
static void bus_write_u8(uint32_t a, uint8_t value) {
    assert(guest_ptr(a));
    memory[a] = value;
}
static void word(uint32_t a, uint32_t value) {
    for (int n = 0; n < 4; ++n) bus_write_u8(a + n, value >> (8 * n));
}
static uint32_t entity_of_handle(uint16_t id) { return id ? 0x4000 + id * 0x100 : 0; }
static void capture() {
    proposed = {bus_read_u8(g_cpu.R[1] + 4), bus_read_u8(g_cpu.R[1] + 5)};
}
static auto lb_dispatch_original(int, uint32_t) { return &capture; }
extern "C" int lb_smart_move_live() { return enabled; }
extern "C" int lb_find_way_live() { return 0; }   // see test_group_targets.cpp

#include "group_hook.inc"

static std::set<Cell> order(int size, int x, int y, bool smart) {
    enabled = smart;
    memory[command + 0x30] = x;
    memory[command + 0x31] = y;
    word(command + 0x1c, size);
    std::set<Cell> result;
    for (int i = 0; i < size; ++i) {
        g_cpu.R[14] = kMoveLoopRet0;
        g_cpu.R[10] = command;
        g_cpu.R[7] = i;
        g_cpu.R[1] = command + 0x2c;
        g_cpu.R[0] = entity_of_handle(i + 1);
        proposed = {-1, -1};
        smart_move_factory(kMoveFactory);
        assert(proposed.first >= 0 && proposed.first < width);
        assert(proposed.second >= 0 && proposed.second < width);
        assert(memory[areas + proposed.second * width + proposed.first] ==
               memory[areas + y * width + x]);
        if (i == 0 || !smart) assert(proposed == Cell(x, y));
        result.insert(proposed);
    }
    return result;
}

int main() {
    memory[map_base + 0x14] = memory[map_base + 0x15] = width;
    word(map_base + 0x2ec, areas);
    word(command + 0x18, handles);
    for (int id = 1; id <= 9; ++id) {
        memory[handles + 2 * (id - 1)] = id;
        word(entity_of_handle(id) + 0xe0, 0x3200);
    }
    word(0x3204, 0x3300);
    memory[0x3315] = memory[0x331d] = 1;
    assert(order(1, 8, 8, true).size() == 1);
    assert(order(7, 8, 8, false).size() == 1);
    const auto open = order(7, 8, 8, true);
    assert(open.size() == 7);
    assert(open == order(7, 8, 8, true));
    // An external blocker mask tests potential conflicts at handoff. The
    // downstream game may snap these targets elsewhere. Report, don't require,
    // the current number of conflicts so a future improvement can reduce it.
    const std::set<Cell> blocked{{8, 7}, {7, 8}, {9, 8}};
    int conflicts = 0;
    for (auto target : open) conflicts += blocked.count(target);
    std::printf("Seven movers, same-area obstacle mask: %d proposed conflicts\n", conflicts);
    for (auto [x, y] : blocked) memory[areas + y * width + x] = 1;
    const auto partitioned = order(7, 8, 8, true);
    assert(partitioned.size() == 7);
    for (auto cell : blocked) assert(!partitioned.count(cell));
    assert(order(9, 0, 0, true).size() == 9);
}
