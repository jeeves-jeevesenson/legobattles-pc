"""Preserve command marks in the world pass beneath the relocated HUD."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    source = Source(
        tree / "runner/vendor/melonds/GPU3D_Soft.cpp",
        "c631ccab93e086e4e3bec1315bd14f33e30742522523edb0f7c2975e2773254c",
    )
    source.replace(
        '        world[a] = w;\n',
        r"""        // Keep the unoccluded command/checkmark and an exact coverage
        // flag for the fog and footprint compositor. Only the private
        // world row carries bit 31, never the actual output line.
        world[a] = DepthBuffer[a] == 4275712u && ((w >> 24) & 31u)
            ? (w | 0x80000000u) : w;
""",
    )
    source.replace(
        '        if (lb_SplitFrame && lb_PolyHud[i]) continue;\n',
        '        if (lb_SplitFrame && lb_PolyHud[i] == 1) continue;\n',
    )
    source.replace(
        r"""        RenderPolygonScanline(gpu, rp, y);
    }
""",
        r"""        if (lb_PolyHud[lb_HudIdx[k]] == 1)
            RenderPolygonScanline(gpu, rp, y);
    }
""",
    )
    source.replace(
        '            lb_PolyHud[i] = hud ? 1 : 0;\n',
        r"""            // The checkmark and command icons (z 502) must be visible
            // UNDER the original brick strip after it moves. Drawing both
            // in the HUD pass destroys that part of the checkmark. Render
            // them in the world pass but keep the row in the split range
            // for the per-pixel coverage mask. Their depth is ahead of
            // all units and health bars.
            lb_PolyHud[i] = hud ? (minz == 4275712u ? 2 : 1) : 0;
""",
    )
    source.write()
