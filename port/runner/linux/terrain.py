"""Patch the generated Linux renderer, leaving the upstream runner untouched."""

from pathlib import Path

if __package__:
    from .anchors import Source
else:
    from anchors import Source


# 0.4.30 and 0.4.32 have identical pre-hooked gpu2d.cpp files.
_GPU = "882063a4259f29329e016f35f435e30d368b214c6b1a53f1c996f1210feefc06"


def apply_map(tree: Path) -> None:
    """Resolve sprite coverage before drawing fog and retain the UI mask."""
    gpu = Source(tree / "runner/src/gpu2d.cpp", _GPU)
    gpu.replace(
        'extern "C" int lb_widemap_fog(int htile, int trow, int gy,\n'
        '                              uint16_t* out);',
        'extern "C" int lb_widemap_fog(int htile, int trow, int gy,\n'
        '                              uint16_t* out, bool pixel_fog);',
    )
    gpu.replace(
        'extern "C" const uint32_t* lb_hud_shift_line(\n'
        '    const uint32_t* line, int y, int width);',
        '''extern "C" const uint32_t* lb_hud_shift_line(
    const uint32_t* line, int y, int width, bool* pixel_fog);
// Published after the composite workers join.
extern "C" {
alignas(64) uint8_t qol_ui[1024][2048];
}''',
    )
    # decode_text_line and decode_bg_line both default to the native path.
    gpu.replace(
        "int left_extra = 0, int right_extra = -1) {",
        "int left_extra = 0, int right_extra = -1, bool pixel_fog = false) {",
        count=2,
    )
    gpu.replace(
        "lb_widemap_fog(lb_ht, lb_tr, y, &lb_e)",
        "lb_widemap_fog(lb_ht, lb_tr, y, &lb_e, pixel_fog)",
    )
    gpu.replace(
        "                             left_extra, right_extra);",
        "                             left_extra, right_extra, pixel_fog);",
    )

    # The original renderer decoded BG2 before asking the rasterizer about
    # this row. Move only the preparation block, retaining its pairing rules.
    anchors = (
        "        // LSW2 PORT PATCH: when the HUD is NOT being anchored",
        "        const uint32_t* const line3d_raw = lb_pair_hold",
        "        /* docs/342: keep the row the composite really used. */",
    )
    for anchor in anchors:
        gpu.check(anchor)
    bg, start, end = (gpu.text.index(anchor) for anchor in anchors)
    if not bg < start < end:
        raise ValueError("Unexpected HUD and background render order")
    gpu.text = (
        gpu.text[:bg]
        + "        // Split rows provide a pixel mask, other rows retain tile-sized holes.\n"
        + gpu.text[start:end]
        + gpu.text[bg:start]
        + gpu.text[end:]
    )
    gpu.replace(
        "        const uint32_t* const line3d =\n            lb_hud_shift_line(",
        "        bool pixel_fog = false;\n"
        "        const uint32_t* const line3d =\n            lb_hud_shift_line(",
    )
    gpu.replace(
        "                lb_reshift_line(line3d_raw, output_width, lb_rs),\n"
        "                y, output_width);",
        "                lb_reshift_line(line3d_raw, output_width, lb_rs),\n"
        "                y, output_width, &pixel_fog);",
    )
    gpu.replace(
        "                           lb_wide_i ? extra_r : -1);",
        "                           lb_wide_i ? extra_r : -1, pixel_fog);",
    )
    gpu.replace(
        "            lb_hud_cover_row(y, output_width);",
        """            lb_hud_cover_row(y, output_width);
        if (output_width > 256 && output_width <= 2048 && unsigned(y) < 1024) {
            if (lb_cover) std::memcpy(qol_ui[y], lb_cover, output_width);
            else std::memset(qol_ui[y], 0, output_width);
        }""",
    )
    gpu.write()
