"""Keep menu hit targets aligned when switching to desktop fullscreen."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    source = Source(
        tree / "runner/src/frontend.cpp",
        "afb8c6e8a378b06b1d4d16dbededd5d7a93dbebdcab1afc71f8604b7cbd17473",
    )
    source.replace(
        '#include "lb_overlay.h"   /* legobattles-decomp */\n',
        r"""#include "lb_field.h"
#include "lb_overlay.h"   /* legobattles-decomp */
""",
    )
    source.replace(
        '                lb_demo_field(&lb_want, &lb_wanth);   /* docs/409 */\n',
        r"""                // Menu and profile screens contain only the original 256x192.
                // Fit the entire picture and publish that rect for touch input.
                int local_x=0,local_y=0;
                if ((SDL_GetWindowFlags(presentation.windows[0]) & SDL_WINDOW_FULLSCREEN)
                    && !lb_field_camera(&local_x,&local_y)) {
                    lb_want=256; lb_wanth=192;
                }
                lb_demo_field(&lb_want, &lb_wanth);   /* docs/409 */
""",
    )
    source.write()
