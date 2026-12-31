// How many units a group has, on the panel (LB-28).
//
// The panel has nine portraits. For a group the game leaves the title line
// above them empty; with more than nine units it says how many there are, in
// the game's own lettering and where a single unit's name stands. Each portrait
// then stands for one kind of unit (lb_select_kinds.inc) and says how many of
// it there are. Only the shown picture is written on, never the game's.
//
// Requires lb_ui_text.

namespace lb_panel_count {
constexpr int kWidth = 256, kHeight = 192;
constexpr int kMiddle = 112, kTop = 16, kLine = 13;   // the title line, measured on "Guardsman"
constexpr int kPortraits = 9;

// Nothing is written there: no pixel stands out from its neighbour's colour.
static bool blank(const uint32_t* top, int x0, int width) {
    if (x0 < 0 || x0 + width > kWidth) return false;
    const uint32_t first = top[kTop * kWidth + x0];
    for (int y = kTop; y < kTop + kLine; ++y)
        for (int x = x0; x < x0 + width; ++x)
            for (int shift = 0; shift < 24; shift += 8) {
                const int a = (int)((first >> shift) & 255u), b = (int)((top[y * kWidth + x] >> shift) & 255u);
                if (a - b > 40 || b - a > 40) return false;
            }
    return true;
}

static uint32_t shade(uint32_t c, int level) {
    if (level >= 16) return c;
    const uint32_t l = (uint32_t)level;
    return (c & 0xFF000000u) | (((c & 0xFF00FFu) * l >> 4) & 0xFF00FFu) | (((c & 0xFF00u) * l >> 4) & 0xFF00u);
}

// "x12" on the lower right of portrait `k`, in the game's pixel size.
constexpr int kLeft = 24, kUpper = 40, kPitch = 32, kHead = 24;   // three rows of three portraits
static void badge(uint32_t* picture, int k, int units, int level) {
    static constexpr uint8_t kDigits[10][6] = {   // four pixels wide
        {6, 9, 9, 9, 9, 6},  {2, 6, 2, 2, 2, 7},  {6, 9, 1, 2, 4, 15}, {14, 1, 6, 1, 1, 14}, {9, 9, 15, 1, 1, 1},
        {15, 8, 14, 1, 1, 14}, {6, 8, 14, 9, 9, 6}, {15, 1, 2, 2, 4, 4}, {6, 9, 6, 9, 9, 6},   {6, 9, 9, 7, 1, 6}};
    static constexpr uint8_t kTimes[6] = {0, 0, 0, 5, 2, 5};          // three wide
    char text[8];
    const int digits = std::snprintf(text, sizeof text, "%d", std::clamp(units, 0, 999));
    const int width = 3 + 5 * digits + 2, height = 8;
    const int right = kLeft + kPitch * (k % 3) + kHead + 1, bottom = kUpper + kPitch * (k / 3) + kHead;
    const int x0 = right - width, y0 = bottom - height;
    const uint32_t bg = shade(0xFF100E18u, level), fg = shade(0xFFF8F8F8u, level);
    for (int y = y0; y < bottom; ++y)
        for (int x = x0; x < right; ++x) picture[y * kWidth + x] = bg;
    int x = x0 + 1;
    const auto glyph = [&](const uint8_t* rows, int wide) {
        for (int j = 0; j < 6; ++j)
            for (int i = 0; i < wide; ++i)
                if (rows[j] >> (wide - 1 - i) & 1) picture[(y0 + 1 + j) * kWidth + x + i] = fg;
        x += wide + 1;
    };
    glyph(kTimes, 3);
    for (int i = 0; i < digits; ++i) glyph(kDigits[text[i] - '0'], 4);
}

// How far the game has faded the panel, 16 for not at all: before a pause it
// goes to black within a few steps. Told from the brick frame above the title,
// against the brightness it had when it last stood still.
struct Fade {
    int full = 0, last = -1, steps = 0;
    int level(const uint32_t* top, bool new_step) {
        const uint32_t c = top[2 * kWidth + 8];
        const int now = (int)std::max({c & 255u, c >> 8 & 255u, c >> 16 & 255u});
        if (now != last) steps = 0;
        else if (new_step) ++steps;
        last = now;
        if (steps >= 15 && now >= 64) full = now;
        if (now == 0) return 0;
        return full ? std::min(16, (16 * now + full / 2) / full) : 16;
    }
};

// `top` itself, or a copy of it with the title and the numbers of the `kinds`
// portraits. One unit alone needs no number. `level` of 16 is how far the game
// has faded the screen: what is written fades with it.
static const uint32_t* titled(const uint32_t* top, int units, const int* each = nullptr, int kinds = 0,
                              int level = 16) {
    if (units <= kPortraits || level <= 0) return top;
    char text[32];
    std::snprintf(text, sizeof text, "%d Units Selected", units);
    const int width = lb_ui_text(nullptr, 0, 0, 0, 0, text), x = kMiddle - width / 2;
    if (!blank(top, x - 1, width + 2)) return top;
    static std::vector<uint32_t> picture;
    picture.assign(top, top + kWidth * kHeight);
    lb_ui_text(picture.data(), kWidth, kHeight, x, kTop, text);
    if (level < 16) {
        const int x0 = std::max(0, x), x1 = std::min(kWidth, x + width + 2);
        for (int y = kTop; y < kUpper; ++y)
            for (int px = x0; px < x1; ++px) {
                const size_t i = (size_t)y * kWidth + (size_t)px;
                if (picture[i] != top[i]) picture[i] = shade(picture[i], level);
            }
    }
    for (int k = 0; each && k < kinds && k < kPortraits; ++k)
        if (each[k] > 1) badge(picture.data(), k, each[k], level);
    return picture.data();
}
}  // namespace lb_panel_count
