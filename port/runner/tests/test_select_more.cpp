// More than nine units in one selection: all nine comparisons or none, the
// panel's number and its portraits, and when the rule holds. The game itself is
// not needed.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "lb_overlay.h"

constexpr uint32_t ram = 0x02000000u;
static std::vector<uint8_t> memory(0x400000u);
static bool guest_ptr(uint32_t a) { return a >= ram && a - ram < memory.size(); }
static uint8_t bus_read_u8(uint32_t a) { return memory.at(a - ram); }
static uint16_t bus_read_u16(uint32_t a) { return uint16_t(memory.at(a - ram) | memory.at(a - ram + 1) << 8); }
static uint32_t bus_read_u32(uint32_t a) { return bus_read_u16(a) | uint32_t(bus_read_u16(a + 2)) << 16; }
static void bus_write_u16(uint32_t a, uint16_t v) {
    memory.at(a - ram) = uint8_t(v);
    memory.at(a - ram + 1) = uint8_t(v >> 8);
}
static void bus_write_u32(uint32_t a, uint32_t v) { bus_write_u16(a, uint16_t(v)); bus_write_u16(a + 2, uint16_t(v >> 16)); }
#include "lb_select.inc"

// Units as the game keeps them: number i at body + i * 0x400, its handle's first
// byte i, the second a check byte.
constexpr uint32_t tab = ram + 0x1000u, tab_list = ram + 0x1800u, chosen = ram + 0x1900u, alive = ram + 0x2000u,
                   body = ram + 0x10000u, records = ram + 0x8000u;
static uint32_t unit_resolve(uint32_t handle) {
    const uint32_t i = bus_read_u8(handle), e = body + i * 0x400u;
    return i < 100 && bus_read_u8(e + 0xDDu) && bus_read_u8(e + 0xDDu) == bus_read_u8(handle + 1u) ? e : 0u;
}
static uint32_t unit_blueprint(uint32_t e) { return bus_read_u32(e + 0x160u); }
#include "lb_select_kinds.inc"

static std::string written;
extern "C" int lb_ui_text(uint32_t* argb, int w, int, int x, int y, const char* text) {
    if (argb) written = text, argb[y * w + x] = 0xFFFFFFFFu;
    return 100;
}
#include "lb_panel_count.inc"

static int replayed = -1, host = -1, guests = 0, way = 0, more = 1;
extern "C" int lb_demo_play_rules2(void) { return replayed; }
extern "C" int lb_rules_host_flags2(void) { return host; }
extern "C" int lb_net_guest_state(void) { return guests; }
extern "C" int lb_rules2_local_flags(void) { return LB_RULE2_SMART_MOVE; }
extern "C" int lb_setting_find_way(void) { return way; }
extern "C" int lb_setting_select_more(void) { return more; }
#include "rules2_live.inc"

static int failed = 0;
static void expect(bool ok, const char* what) {
    if (ok) return;
    ++failed;
    std::printf("FAILED: %s\n", what);
}
static void cartridge() {
    std::fill(memory.begin(), memory.end(), uint8_t(0));
    for (const auto& p : lb_select::kPlaces) bus_write_u16(p.at, p.compare | 9u);
}
static int panel(uint32_t shown, uint32_t selected) {
    bus_write_u32(tab + 0x58u, shown);
    bus_write_u32(lb_select::kSelectedCount, selected);
    return lb_select::group_count(tab);
}

// The selection, one letter for each unit's kind; every unit has 100 of 100.
static void select(const std::string& kinds) {
    for (size_t i = 0; i < kinds.size(); ++i) {
        const uint32_t e = body + uint32_t(i) * 0x400u, record = records + uint32_t(kinds[i] - 'a') * 0x100u;
        std::fill_n(memory.begin() + (e - ram), 0x400, uint8_t(0));
        bus_write_u16(e + 0xDDu, 7);
        bus_write_u32(e + 0xE0u, alive);
        bus_write_u32(alive + 4u, alive + 0x10u);
        bus_write_u16(e + 0x227u, 1);
        bus_write_u16(e + 0x114u, 0xFFFFu);
        bus_write_u32(e + 0x160u, record);
        bus_write_u16(record + 0x62u, 100);
        bus_write_u16(e + 0x1A0u, 100);
        bus_write_u16(chosen + 2u * uint32_t(i), uint16_t(i | 7u << 8));
    }
    bus_write_u32(lb_select::kSelectedCount - 4u, chosen);
    bus_write_u32(lb_select::kSelectedCount, uint32_t(kinds.size()));
    bus_write_u32(tab + 0x54u, tab_list);
    bus_write_u32(tab + 0x390u, 2u);
}
static std::string drawn(std::vector<int> filled, bool enabled = true) {
    for (size_t i = 0; i < filled.size(); ++i) bus_write_u16(tab_list + 2u * uint32_t(i), uint16_t(filled[i] | 7 << 8));
    bus_write_u32(tab + 0x58u, uint32_t(filled.size()));
    lb_select::arrange(tab, enabled);
    std::string s;
    for (uint32_t i = 0; i < bus_read_u32(tab + 0x58u); ++i) s += std::to_string(bus_read_u8(tab_list + 2u * i)) + " ";
    return s;
}
static std::string numbers(bool enabled = true) {
    int each[9];
    std::string s;
    for (int i = 0, n = lb_select::panel_kinds(tab, each, enabled); i < n; ++i) s += std::to_string(each[i]) + " ";
    return s;
}
static void portraits() {
    using lb_select::sevenths;
    const std::vector<int> nine{0, 1, 2, 3, 4, 5, 6, 7, 8};
    select("abbccccccddde");
    expect(drawn(nine) == "0 1 3 9 12 " && numbers() == "1 2 6 3 1 ", "one portrait for each kind, in the selection's order");
    expect(lb_select::panel_total(tab) == 13 && lb_select::panel_units(tab) == 13, "the title still counts all");
    bus_write_u16(body + 3 * 0x400u + 0x1A0u, 10);   // the one that is shown is nearly dead, five are well
    expect(sevenths(0, 7) == 7 && sevenths(2, 0) == 5 && sevenths(5, 3) == 3, "a bar is that of the whole kind");
    bus_write_u16(body + 4 * 0x400u + 0xDDu, 0);     // one falls; the game has not filled the panel again yet
    sevenths(0, 7);
    expect(numbers() == "1 2 5 3 1 " && lb_select::panel_units(tab) == 12, "a loss counts at once in badges and title");

    // Switching the rule off mid-battle: trim to nine, suppress all LB-28 panel hooks, and restore order.
    expect(lb_select::group_count(tab, false) == 5 && lb_select::panel_total(tab, false) == 0 &&
           lb_select::panel_units(tab, false) == 0 && numbers(false).empty() && sevenths(2, 1, false) == 1,
           "with the switch off, no LB-28 panel override activates");
    expect(lb_select::trim_to_nine() && bus_read_u32(lb_select::kSelectedCount) == 9u && !lb_select::trim_to_nine(),
           "trim_to_nine caps selection at nine once");
    expect(drawn({0, 1, 3, 2, 5, 6, 7, 8}, false) == "0 1 2 3 5 6 7 8 " && !lb_select::g_grouped && numbers().empty(),
           "toggling off mid-battle restores living units in selection order");
    select("abbccccccddde");
    expect(drawn(nine, false) == "0 1 2 3 4 5 6 7 8 " && !lb_select::g_grouped && numbers(false).empty(),
           "with the switch off, arrange never groups portraits");

    select("aaaaaaaaaaaa");
    expect(drawn(nine) == "0 " && numbers() == "12 ", "an army of one kind");
    select("aaaaaaaaaabb");
    expect(sevenths(0, 4) == 7 && numbers() == "12 ", "another selection waits for the panel");
    select("abcdefghijkl");
    expect(drawn(nine) == "0 1 2 3 4 5 6 7 8 " && numbers() == "1 1 1 1 1 1 1 1 1 " &&
           lb_select::panel_units(tab) == 12, "more kinds than portraits still counts all living units");

    select("abbbbbbbbb");
    expect(drawn(nine) == "0 1 ", "ten");
    select("abbbbbbbb");
    expect(drawn({0, 1, 8, 2, 3, 4, 5, 6, 7}) == "0 1 2 3 4 5 6 7 8 " && numbers().empty(), "back at nine: every unit, in order");
    bus_write_u16(body + 0x1A0u, 50);
    expect(sevenths(0, 3) == 3, "and its own bar");
    expect(drawn({4, 2, 0}) == "4 2 0 ", "the game's own list is not touched below ten");

    select("aaaaaaaaaaaa");
    drawn(nine);
    select("b");                                     // one unit: the game does not draw a group
    bus_write_u32(tab + 0x58u, 1u), bus_write_u32(tab + 0x390u, 1u);
    expect(sevenths(0, 2) == 2 && numbers().empty(), "from an army to one unit");
    lb_select::arrange(0);
    expect(numbers().empty(), "no panel");
}

int main() {
    using lb_select::kMany, lb_select::kNine, lb_select::set_limit;
    cartridge();
    const auto stock = memory;
    expect(set_limit(kMany), "the limit is raised");
    expect(bus_read_u16(0x020E27E8u) == 0x2840u && bus_read_u16(0x020E2A6Cu) == 0x2F40u, "cmp r0,#64 and cmp r7,#64");
    size_t changed = 0;
    for (size_t i = 0; i < memory.size(); ++i) changed += memory[i] != stock[i];
    expect(changed == 9, "nine bytes change and no others");
    expect(set_limit(kMany), "raised twice is raised once");
    expect(set_limit(kNine) && memory == stock, "switched off, the game is the cartridge's again");

    for (const auto& p : lb_select::kPlaces) {   // another version of the game, or not loaded yet
        cartridge();
        bus_write_u16(p.at, 0x2805u);
        const auto before = memory;
        expect(!set_limit(kMany) && memory == before, "one unknown place leaves all as they are");
    }

    expect(lb_select::limit_for(true) == kMany && lb_select::limit_for(false) == kNine, "live cap is 64 on, 9 off");

    bus_write_u32(tab + 0x390u, 2u);
    expect(lb_select::group_count(0) == 0, "no panel");
    expect(panel(0, 1) == 0 && panel(2, 2) == 2 && panel(8, 8) == 8, "fewer than nine: the panel's own number");
    expect(panel(9, 9) == 9 && panel(9, 23) == 23 && panel(9, 64) == 64, "a full panel shows the number of all");
    expect(panel(9, 4) == 9 && panel(9, 1000) == 64 && panel(3, 23) == 23, "a list that is just changing, one for each kind");
    expect(lb_select::group_count(tab, false) == 3 && lb_select::panel_total(tab, false) == 0,
           "with the switch off, group count stays at shown portraits and panel_total is 0");

    bus_write_u32(tab + 0x390u, 2u);
    panel(9, 23);
    expect(lb_select::panel_total(tab) == 23, "a group on the panel");
    bus_write_u32(tab + 0x390u, 1u);
    expect(lb_select::panel_total(tab) == 0 && lb_select::panel_total(0) == 0, "one unit, no panel");

    std::vector<uint32_t> top(256u * 192u, 0xFF2A2030u);
    const auto untouched = top;
    expect(lb_panel_count::titled(top.data(), 9) == top.data(), "nine portraits need no number");
    const uint32_t* shown = lb_panel_count::titled(top.data(), 26);
    expect(shown != top.data() && written == "26 Units Selected" && shown[16 * 256 + 62] == 0xFFFFFFFFu, "26 in the title line");
    expect(top == untouched, "the game's own picture stays");

    const int each[] = {1, 26, 2};
    top[20 * 256 + 100] = 0xFFF8F8F8u;
    expect(lb_panel_count::titled(top.data(), 26) == top.data(), "a line with something in it is left alone");
    expect(lb_panel_count::titled(top.data(), 29, each, 3) == top.data(),
           "a non-blank title line suppresses portrait badges too");

    top[20 * 256 + 100] = 0xFF2A2030u;
    shown = lb_panel_count::titled(top.data(), 29, each, 3);
    int changed_in[5] = {};
    for (int i = 0; i < 256 * 192; ++i)
        if (shown[i] != top[size_t(i)]) {
            const int x = i % 256, y = i / 256;
            ++changed_in[y == 16 && x == 62 ? 4
                         : y >= 56 && y < 64 && x >= 66 && x < 81 ? 1
                         : y >= 56 && y < 64 && x >= 103 && x < 113 ? 2
                         : x < 56 ? 0 : 3];
        }
    expect(changed_in[4] == 1 && changed_in[0] == 0 && changed_in[1] == 15 * 8 && changed_in[2] == 10 * 8 && changed_in[3] == 0,
           "title plus x26 and x2 on the lower right of their portraits, nothing on a single unit's");
    const uint32_t bright = shown[58 * 256 + 104], bright_title = shown[16 * 256 + 62];
    const uint32_t* faded = lb_panel_count::titled(top.data(), 29, each, 3, 4);
    const uint32_t dark = faded[58 * 256 + 104], dark_title = faded[16 * 256 + 62];
    expect((dark & 255u) == (bright & 255u) / 4 && dark >> 24 == bright >> 24 &&
           (dark_title & 255u) == (bright_title & 255u) / 4 && dark_title >> 24 == bright_title >> 24,
           "both title and badges fade with the screen");
    expect(lb_panel_count::titled(top.data(), 29, each, 3, 0) == top.data(), "nothing is written on a black screen");
    lb_panel_count::Fade fresh;
    std::vector<uint32_t> black(256u * 192u, 0xFF000000u);
    expect(fresh.level(black.data(), true) == 0, "a black screen fades to zero even before full locks in");
    lb_panel_count::Fade fade;
    std::vector<uint32_t> frame(256 * 192, 0xFFDC2C2Cu);
    const auto step = [&](uint32_t c, int steps) {   // five pictures for each step of the game
        int level = 0;
        frame[2 * 256 + 8] = c;
        for (int i = 0; i < 5 * steps; ++i) level = fade.level(frame.data(), i % 5 == 0);
        return level;
    };
    expect(step(0xFFDC2C2Cu, 20) == 16 && step(0xFF6E1616u, 2) == 8 && step(0xFF370B0Bu, 2) == 4 && step(0xFF000000u, 60) == 0,
           "how far the panel has faded");
    expect(step(0xFF6E1616u, 2) == 8 && step(0xFFDC2C2Cu, 1) == 16, "and back after the pause");
    expect(step(0xFF2C2CB0u, 20) == 16, "another team's frame");
    portraits();
    cartridge();

    const auto on = [] { return (lb_rules2_live() & LB_RULE2_SELECT_MORE) != 0; };
    expect(on(), "offline: on");
    more = 0;
    expect(!on(), "offline, switched off");
    more = 1, guests = 1;
    expect(!on(), "a match with others: nine");
    guests = 0, host = 0;
    expect(!on(), "in somebody's lobby: the host's rules");
    host = -1, replayed = LB_RULE2_FIND_WAY;
    expect(!on(), "an older recording: nine");
    replayed = LB_RULE2_SELECT_MORE, more = 0;
    expect(on(), "a recording made with it, whatever the setting says");
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
