"""Fit the camera to small missions and adapt high-resolution model sampling."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    source = Source(tree / "runner/src/frontend.cpp")
    source.replace(
        '#include <SoundTouch.h>\n',
        r"""extern "C" int lb_fit_small_maps(void);
#include <SoundTouch.h>
""",
    )
    source.replace(
        '#include "lb_hires_front.inc"  /* legobattles-decomp docs/434 */\n',
        r"""extern "C" int lb_auto_quality();
#include "lb_hires_front.inc"  /* legobattles-decomp docs/434 */
""",
    )
    source.replace(
        '            float lb_pscale = lb_setting_pixel_scale();\n',
        r"""            // Fit narrow missions one axis at a time. Never enlarge a
            // mission's world rectangle, touch its script or stretch art.
            int fit_world_w = 0, fit_world_h = 0;
            float lb_pscale = lb_setting_pixel_scale();
""",
    )
    source.replace(
        '                        const float lb_floor = lb_fw > lb_fh ? lb_fw : lb_fh;\n',
        r"""                        const bool fit = lb_fit_small_maps() && lb_demo_state() == 0;
                        if (fit) {
                            fit_world_w = lb_wow;
                            fit_world_h = lb_woh;
                        }
                        const float lb_floor = fit ? std::min(lb_fw,lb_fh) : std::max(lb_fw,lb_fh);
""",
    )
    source.replace(
        '                lb_demo_field(&lb_want, &lb_wanth);   /* docs/409 */\n',
        r"""                if (fit_world_w >= 256 && fit_world_h >= 192) {
                    lb_want = std::min(lb_want, fit_world_w);
                    lb_wanth = std::min(lb_wanth, fit_world_h);
                }
                lb_demo_field(&lb_want, &lb_wanth);   /* docs/409 */
""",
    )
    source.replace(
        '            float lb_s = lb_sx > lb_sy ? lb_sx : lb_sy;\n',
        r"""            // Fit the mission to the window once either axis hits its
            // boundary. The existing field rectangle keeps touch and HUD
            // mapping on the same inset. Keep cover for ordinary rounding.
            const bool fit_mission = (lb_gw == fit_world_w && lb_sx > lb_sy)
                                  || (lb_ghh == fit_world_h && lb_sy > lb_sx);
            float lb_s = fit_mission ? std::min(lb_sx,lb_sy) : std::max(lb_sx,lb_sy);
""",
    )
    source.replace(
        '        if (skip_now != intro_skip) {\n',
        r"""        perf_turbo = turbo_active;
        if (skip_now != intro_skip) {
""",
    )
    source.write()
