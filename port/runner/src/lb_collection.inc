// Read only the loaded profile's committed flags. Mission play can change
// the working flags before a win, so mark the latter separately.
static bool collection_open = false;

static void draw_collection() {
    if (lb_net_guest_state() > 0) collection_open = false;
    if (!collection_open) return;
    const auto size = ImGui::GetIO().DisplaySize;
    if (size.x < 300 || size.y < 240) {
        collection_open = false;
        return;
    }
    const float scale = std::min({size.x / 850.f, size.y / 620.f, 2.0f});
    const float x = (size.x - 760 * scale) / 2, y = (size.y - 537 * scale) / 2;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    auto pt = [&](float u, float v) { return ImVec2(roundf(x + u * scale), roundf(y + v * scale)); };
    auto box = [&](float u, float v, float w, float h, ImU32 col, float radius = 3) {
        dl->AddRectFilled(pt(u, v), pt(u + w, v + h), col, radius * scale);
    };
    auto text = [&](float u, float v, float sz, ImU32 color, const char* s) {
        dl->AddText(ImGui::GetFont(), roundf(sz * scale), pt(u, v), color, s);
    };
    constexpr ImU32 ink = IM_COL32(12, 24, 46, 255), gold = IM_COL32(255, 206, 63, 255),
                    light = IM_COL32(239, 247, 255, 255), muted = IM_COL32(168, 196, 226, 255),
                    tile = IM_COL32(41, 64, 97, 255), green = IM_COL32(97, 226, 182, 255);
    box(-4, -4, 768, 545, IM_COL32(2, 7, 16, 185), 16);
    box(0, 0, 760, 537, ink, 12);
    box(26, 24, 7, 32, gold);
    text(46, 24, 27, light, "Campaign collection");
    text(627, 31, 14, muted, "F7   CLOSE");
    char name[64] = {}, buf[128];
    auto readable = [](uint32_t addr) { return addr >= 0x02000000u && addr < 0x023fff00u; };
    auto bitset = [&](uint32_t header, uint32_t count) -> uint32_t {
        if (!readable(header) || bus_read_u32(header + 4) != count) return 0;
        uint32_t p = bus_read_u32(header + 12);
        return readable(p) ? p : 0;
    };
    // The two permanent bitsets track unlocks and purchases separately.
    // The third is provisional until a successful mission is saved.
    const uint32_t manager = bus_read_u32(0x021585A8u);
    const uint32_t unlocked = readable(manager) ? bitset(manager + 4, 289) : 0;
    const uint32_t owned = readable(manager) ? bitset(manager + 20, 289) : 0;
    const uint32_t working = readable(manager) ? bitset(manager + 36, 289) : 0;
    const uint32_t campaigns = bitset(0x02154E18, 91);
    if (!unlocked || !owned || !campaigns || lb_net_profile_name(name, sizeof name) <= 0) {
        text(35, 235, 20, light, "Choose a profile to see your collection.");
        text(35, 270, 16, muted, "Press F7 to close this panel.");
        return;
    }
    auto bit = [](uint32_t addr, int i) { return addr && ((bus_read_u8(addr + i / 8) >> (i % 8)) & 1); };
    auto count = [&](uint32_t addr, int base, int n) {
        int v = 0;
        for (int i = 0; i < n; i++) v += bit(addr, base + i);
        return v;
    };
    std::snprintf(buf, sizeof buf, "%s    /    %d of 90 missions complete", name, count(campaigns, 0, 90));
    text(28, 71, 16, muted, buf);
    std::snprintf(buf, sizeof buf, "%d / 90 minikits", count(unlocked, 199, 90));
    text(540, 70, 17, gold, buf);
    box(28, 103, 704, 1, tile);
    text(28, 119, 15, muted, "STORY");
    for (int i = 0; i < 3; ++i) {
        std::snprintf(buf, sizeof buf, "ACT %d", i + 1);
        text(238 + 166 * i, 119, 15, muted, buf);
    }
    // Each story's 15 minikit slots are contiguous in the unlocked flags.
    // The six stories use different act lengths and a separate ordering.
    struct Story {
        const char* label;
        int first;
        int acts[3];
    };
    static constexpr Story stories[] = {{"King", 229, {5, 6, 4}},
                                        {"Brickbeard", 259, {5, 5, 5}},
                                        {"Gemma", 199, {6, 5, 4}},
                                        {"Wizard", 244, {6, 5, 4}},
                                        {"Broadside", 274, {5, 5, 5}},
                                        {"Alien Commander", 214, {5, 5, 5}}};
    for (int r = 0; r < 6; r++) {
        const Story& story = stories[r];
        int base = story.first, v = 150 + r * 35;
        text(28, v, 16, count(unlocked, base, 15) == 15 ? green : light, story.label);
        for (int act = 0; act < 3; act++) {
            for (int i = 0; i < story.acts[act]; i++, base++) {
                const bool got = bit(unlocked, base), pending = !got && bit(working, base);
                int u = 238 + act * 166 + i * 24;
                box(u, v, 19, 20, got ? gold : pending ? green : tile);
                std::snprintf(buf, sizeof buf, "%d", i + 1);
                text(u + 5, v + 3, 13, got || pending ? ink : muted, buf);
            }
        }
    }
    box(28, 368, 11, 11, gold);
    text(48, 365, 14, muted, "Collected");
    box(193, 368, 11, 11, green);
    text(213, 365, 14, muted, "In this mission");
    box(406, 368, 11, 11, tile);
    text(426, 365, 14, muted, "Missing");
    box(28, 398, 704, 1, tile);
    const char* labels[] = {"Red bricks", "Figures owned", "Maps", "Concept art"};
    const int counts[] = {
        count(unlocked, 181, 18), count(owned, 96, 85), count(unlocked, 0, 30), count(unlocked, 30, 66)};
    const int totals[] = {18, 85, 30, 66};
    for (int i = 0; i < 4; i++) {
        const int left = 28 + i * 179;
        text(left, 414, 15, muted, labels[i]);
        std::snprintf(buf, sizeof buf, "%d / %d", counts[i], totals[i]);
        text(left, 440, 21, light, buf);
    }
    std::snprintf(buf,
                  sizeof buf,
                  "%d figures unlocked. Check Extras to buy the ones you want.",
                  count(unlocked, 96, 85));
    text(28, 480, 14, muted, buf);
    text(28, 505, 14, gold, "Game running    /    F7 or Esc to close");
}
