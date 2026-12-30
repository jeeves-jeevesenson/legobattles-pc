"""Add the Linux motion buffers and the common battlefield row mixer."""

from pathlib import Path

if __package__:
    from .anchors import Source
else:
    from anchors import Source

# Inputs are the terrain stage's gpu2d.cpp and the maintained lb_wide2d.inc.
_MAP_GPU = "cf2e151e9677932eda1475d04647b26d09b967b2ebcd1e10874599d6457ff742"
_WIDE = "3f0ae0495fe8a17203fb5c2cfe923165e79be1ac3b9aa52877f7cb5a32dc04c2"


def apply(tree: Path) -> None:
    """Patch the generated copies only. Run after terrain.apply_map()."""
    src = tree / "runner/src"
    gpu = Source(src / "gpu2d.cpp", _MAP_GPU)
    wide = Source(src / "lb_wide2d.inc", _WIDE)
    gpu.replace(
        "alignas(64) uint8_t qol_ui[1024][2048];\n}",
        """alignas(64) uint8_t qol_ui[1024][2048];
alignas(64) uint8_t mv_kind[1024][2048];
alignas(64) uint32_t mv_under[1024][2048];
void motion_snapshot(int);
void motion_pick(int, int, int);
}""",
    )
    gpu.replace(
        "                if (y == 191) {\n                    const int lb_oh =",
        "                if (y == 191) {\n"
        "                    motion_snapshot(g_front ^ 1);\n"
        "                    const int lb_oh =",
    )
    gpu.replace(
        "    lb_hud_set_list_band(lb_band_render(), lb_band_render_y());",
        "    if (engine == 0) motion_pick(lb_pair_hold, lb_use_snap, g_front);\n"
        "    lb_hud_set_list_band(lb_band_render(), lb_band_render_y());",
    )

    # Both 4- and 8-bit indexed tiles use index zero for transparency.
    loop = (
        "            for (int k = 0; k < run; ++k) {\n"
        "                const uint32_t px = tx + static_cast<uint32_t>(k);"
    )
    gpu.replace(
        loop,
        """            if (!row) {
                std::memset(out.color.data() + x, 0, run * sizeof(uint16_t));
                x += run;
                continue;
            }
""" + loop,
        count=2,
    )

    # Rows that bypass the fast compositor must not inherit motion from
    # the previous frame. mv_under is read only when mv_kind is 132.
    gpu.replace(
        "        if (lb_fast)\n            lb_fast_row(",
        """        if (!lb_fast && unsigned(y) < 1024 && output_width <= 2048)
            std::memset(mv_kind[y], 0, output_width);
        if (lb_fast)
            lb_fast_row(""",
    )
    gpu.replace(
        "lb_ht_have ? lb_ht_row : nullptr, lb_ht_lo, lb_ht_hi);",
        "lb_ht_have ? lb_ht_row : nullptr, lb_ht_lo, lb_ht_hi, y);",
    )
    wide.replace(
        "int ht_lo = 0, int ht_hi = 0) {\n    LbFastLayer layer[4];",
        """int ht_lo = 0, int ht_hi = 0,
                 int out_y = -1) {
    const bool track = unsigned(out_y) < 1024 && width <= 2048;
    uint8_t* const kind = track ? mv_kind[out_y] : nullptr;
    uint32_t* const under = track ? mv_under[out_y] : nullptr;
    LbFastLayer layer[4];""",
    )
    after = "    const uint8_t base_target = backdrop.target, base_order = backdrop.order;\n"
    wide.replace(after, after + _FIELD_ROW)
    # The generic stack may include more layers below BG1. When BG1 itself
    # is blended its raw colour is insufficient to recover that background.
    before = "        if (layer_row) layer_row[x] = static_cast<uint8_t>(top_o + 1);"
    wide.replace(
        before,
        """        if (kind) {
            kind[x] = top_t == 4 && effect == 1 && (bldcnt & 4) ? 68 : top_t;
            if (top_t == 1 && top_a5 == 31 && below_t == 2 && !(cover && cover[x]) &&
                mbmode != 1 && mbmode != 2 && effect <= 1 && !(effect == 1 && (bldcnt & 2))) {
                kind[x] = 132;
                under[x] = to_rgb32(below_c);
            }
        }
""" + before,
    )
    # No output file is changed until both inputs and all anchors pass.
    gpu.write()
    wide.write()


_FIELD_ROW = """    // A native BG3 strip is usually transparent. Keep any populated
    // strip and the widened building-placement layer on the general path.
    if (n == 4 && layer[0].target == 8 && layer[0].width == 256) {
        uint16_t bits = 0;
        for (int i = 0; i < 256; ++i) bits |= layer[0].color[i];
        if (!(bits & 0x8000u)) {
            layer[0] = layer[1];
            layer[1] = layer[2];
            layer[2] = layer[3];
            n = 3;
        }
    }

    // Common case in battle, front to back: fog, 3D, terrain. Resolve
    // those candidates directly instead of walking the stack per pixel.
    if (n == 3 && layer[0].target == 4 && layer[0].width == width &&
        layer[1].color == nullptr && layer[2].target == 2 &&
        layer[2].width == width && !ht_row && width > 256 &&
        effect <= 1 && mbmode != 1 && mbmode != 2 && !layer_row) {
        const auto* terrain = layer[2].color;
        const auto* fog = layer[0].color;
        const auto* rgba = rgb32_lut();
        const uint32_t clear = to_rgb32(base_color);
        const unsigned mask = bldcnt >> 8;
        const bool mix_fog = effect == 1 && (bldcnt & 4);
        const bool mix_ground = effect == 1 && (bldcnt & 2) && (mask & base_target);
        const bool mix_base = effect == 1 && (bldcnt & base_target) && (mask & base_target);
        for (int x = 0; x < width; ++x) {
            const uint32_t c3 = line3d[x], a = (c3 >> 24) & 31;
            const uint16_t f = fog[x], t = terrain[x];
            const bool ground = (t & 0x8000u) != 0;
            const unsigned under_t = ground ? 2u : unsigned(base_target);
            const bool blocked = cover && cover[x];
            const bool covered_fog = (f & 0x8000u) && !blocked;
            if (kind) {
                kind[x] = covered_fog ? (mix_fog ? 68 : 4) : (a ? 1 : under_t);
                // Only a fully opaque sprite above known terrain may move.
                // Here the backdrop is the only possible layer below BG1.
                if (!covered_fog && a == 31 && ground && !blocked) {
                    kind[x] = 132;
                    under[x] = mix_ground ? to_rgb32(blend(rgb6(t), base_color, eva, evb))
                                          : rgba[t & 0x7fffu];
                }
            }
            if (covered_fog) {
                if (mix_fog && (mask & (a ? 1u : under_t))) {
                    const uint32_t behind = a ? (c3 & 0x003F3F3Fu) :
                                            (ground ? rgb6(t) : base_color);
                    dst[x] = to_rgb32(blend(rgb6(f), behind, eva, evb));
                } else dst[x] = rgba[f & 0x7fffu];
            } else if (a) {
                uint32_t color = c3 & 0x003F3F3Fu;
                if (mask & under_t)
                    color = blend5(color, ground ? rgb6(t) : base_color, a);
                dst[x] = to_rgb32(color);
            } else if (ground) {
                dst[x] = mix_ground ? to_rgb32(blend(rgb6(t), base_color, eva, evb))
                                    : rgba[t & 0x7fffu];
            } else {
                dst[x] = mix_base ? to_rgb32(blend(base_color, base_color, eva, evb)) : clear;
            }
        }
        return;
    }

"""
