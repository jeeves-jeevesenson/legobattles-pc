// More than nine units in one selection (LB-28).
//
// The game's list of selected units grows by itself, and an order carries its
// units with their number in one byte. Nine is only a number in nine
// comparisons: the seven steps of the selection box (one for each kind of
// unit), the units of one kind on the screen, and the units an order is given
// to. The switch raises all nine or none.
//
// Requires bus_read_u16, bus_read_u32, bus_write_u16 and guest_ptr.

namespace lb_select {
constexpr uint32_t kNine = 9u;
constexpr uint32_t kMany = 64u;              // the port's own army and group keys stop there too
constexpr uint32_t kSelectedCount = 0x0215802Cu;
struct Place {
    uint32_t at;
    uint16_t compare;                        // thumb: cmp rN, #0
};
constexpr Place kPlaces[] = {
    {0x020E27E8u, 0x2800u}, {0x020E281Cu, 0x2800u}, {0x020E2850u, 0x2800u}, {0x020E2884u, 0x2800u},
    {0x020E28B8u, 0x2800u}, {0x020E28ECu, 0x2800u}, {0x020E2920u, 0x2800u},   // the box
    {0x020E2A6Cu, 0x2F00u},                                                   // who gets the order
    {0x020E348Cu, 0x2800u},                                                   // all of one kind
};

static bool holds(uint32_t limit) {
    for (const Place& p : kPlaces)
        if (bus_read_u16(p.at) != (p.compare | limit)) return false;
    return true;
}
// False when the game's code is not loaded yet or is another version's.
static bool set_limit(uint32_t limit) {
    if (holds(limit)) return true;
    if (!holds(limit == kMany ? kNine : kMany)) return false;
    for (const Place& p : kPlaces) bus_write_u16(p.at, (uint16_t)(p.compare | limit));
    return true;
}

static uint32_t limit_for(bool more) { return more ? kMany : kNine; }

static bool trim_to_nine() {
    if (bus_read_u32(kSelectedCount) <= kNine) return false;
    bus_write_u32(kSelectedCount, kNine);
    return true;
}

// How many units the group panel stands for (InfoTab +0x390 is 2 for a group).
// It has nine portraits at most (+0x58); of more units the selection knows the
// number while the switch is live.
static int group_count(uint32_t infotab, bool more = true) {
    if (!guest_ptr(infotab)) return 0;
    const uint32_t shown = bus_read_u32(infotab + 0x58u), all = bus_read_u32(kSelectedCount);
    const uint32_t n = more && bus_read_u32(infotab + 0x390u) == 2u && all > kNine ? all : shown;
    return (int)(n < kMany ? n : kMany);
}

// The same, only while the panel stands for several units and the switch is live.
static int panel_total(uint32_t infotab, bool more = true) {
    return more && guest_ptr(infotab) && bus_read_u32(infotab + 0x390u) == 2u ? group_count(infotab, true) : 0;
}
}  // namespace lb_select
