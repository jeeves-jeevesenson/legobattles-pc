// One portrait for each kind of unit, when more than nine are selected (LB-28).
//
// The group panel has nine portraits (InfoTab +0x54 their units, +0x58 how
// many) and fills them from the selection whenever it changes. With more than
// nine units it is given one unit of each kind instead, so the game draws the
// portraits, their colours and the empty places itself, and a press on one
// takes a unit of that kind out through the game's own handler. The health bar
// under a portrait is that of all units of the kind together; their number is
// written on the shown picture (lb_panel_count.inc).
//
// Requires lb_select.inc, bus_read_u8, unit_resolve and unit_blueprint.

namespace lb_select {
struct Kinds {
    int n = 0, total = 0;
    struct {
        uint32_t record = 0;                 // the blueprint's: a custom unit has its own
        uint16_t first = 0;                  // handle of the unit that stands for them
        int units = 0;
        uint32_t health = 0, full = 0;
    } of[kNine];
};
static Kinds g_kinds;                        // as the panel showed them last
static bool g_grouped = false;               // the panel's list was left with one unit per kind

// The unit behind a handle, or 0 for one the panel leaves out (FUN_0208727C).
static uint32_t panel_unit(uint32_t handle) {
    const uint32_t e = unit_resolve(handle);
    if (!e) return 0;
    const uint32_t a = bus_read_u32(e + 0xE0u), b = guest_ptr(a) ? bus_read_u32(a + 4u) : 0u;
    return guest_ptr(b) && !bus_read_u8(b + 8u) && bus_read_u8(e + 0x227u) && !unit_resolve(e + 0x114u) ? e : 0u;
}

// The selection by kinds, in its own order. A tenth kind has no portrait.
static Kinds selected_kinds() {
    Kinds k;
    const uint32_t handles = bus_read_u32(kSelectedCount - 4u);
    const uint32_t all = bus_read_u32(kSelectedCount);
    for (uint32_t i = 0; guest_ptr(handles) && i < all && i < kMany; ++i) {
        const uint32_t e = panel_unit(handles + 2u * i), record = e ? unit_blueprint(e) : 0u;
        if (!record) continue;
        ++k.total;
        int at = 0;
        while (at < k.n && k.of[at].record != record) ++at;
        if (at == (int)kNine) continue;
        if (at == k.n) {
            k.of[k.n].record = record;
            k.of[k.n++].first = bus_read_u16(handles + 2u * i);
        }
        ++k.of[at].units;
        k.of[at].health += bus_read_u16(e + 0x1A0u);
        k.of[at].full += bus_read_u16(record + 0x62u);
    }
    return k;
}

// In front of FUN_020D4258, which draws the portraits of the panel's list. The
// list only ever gets shorter here. Back at nine or fewer (or with the switch
// turned off), it is the selection in order.
static void arrange(uint32_t infotab, bool more = true) {
    const uint32_t handles = guest_ptr(infotab) ? bus_read_u32(infotab + 0x54u) : 0u;
    const uint32_t selected = bus_read_u32(kSelectedCount - 4u), all = bus_read_u32(kSelectedCount);
    const bool grouped = g_grouped;
    g_grouped = false;
    g_kinds = Kinds{};
    if (!guest_ptr(handles) || !guest_ptr(selected)) return;
    const uint32_t shown = bus_read_u32(infotab + 0x58u);
    if (more && all > kNine) {
        const Kinds k = selected_kinds();
        if (!k.n || (uint32_t)k.n > shown) return;
        for (int i = 0; i < k.n; ++i) bus_write_u16(handles + 2u * (uint32_t)i, k.of[i].first);
        bus_write_u32(infotab + 0x58u, (uint32_t)k.n);
        g_kinds = k;
        g_grouped = true;
    } else if (grouped) {
        uint16_t list[kNine];
        uint32_t n = 0;
        const uint32_t cap = all < kNine ? all : kNine;
        for (uint32_t i = 0; i < cap; ++i)
            if (panel_unit(selected + 2u * i)) list[n++] = bus_read_u16(selected + 2u * i);
        for (uint32_t i = 0; n == shown && i < n; ++i) bus_write_u16(handles + 2u * i, list[i]);
    }
}

// In front of FUN_020D4B0C(InfoTab, portrait, sevenths), a portrait's health
// bar, drawn anew with every picture: the kind's sevenths for the one unit's.
static uint32_t sevenths(uint32_t portrait, uint32_t own, bool more = true) {
    if (!more || !g_grouped || bus_read_u32(kSelectedCount) <= kNine || portrait >= (uint32_t)g_kinds.n) return own;
    if (portrait == 0) {
        const Kinds k = selected_kinds();    // with other kinds the panel is about to be filled again
        bool same = k.n == g_kinds.n;
        for (int i = 0; same && i < k.n; ++i) same = k.of[i].record == g_kinds.of[i].record;
        if (same) g_kinds = k;
    }
    const auto& k = g_kinds.of[portrait];
    return k.full ? std::min(7u, 7u * k.health / k.full) : own;
}

// Living units shown by the group panel, filtered the same way as the badges.
static int panel_units(uint32_t infotab, bool more = true) {
    const int total = panel_total(infotab, more);
    if (total <= (int)kNine) return total;
    return g_grouped ? g_kinds.total : total;
}

// The number of units behind each portrait; 0 while every unit has its own.
static int panel_kinds(uint32_t infotab, int units[kNine], bool more = true) {
    if (!more || !g_grouped || panel_units(infotab, true) <= (int)kNine) return 0;
    for (int i = 0; i < g_kinds.n; ++i) units[i] = g_kinds.of[i].units;
    return g_kinds.n;
}
}  // namespace lb_select
