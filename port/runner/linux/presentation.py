"""Schedule intermediate presentations without advancing emulation or audio."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    source = Source(tree / "runner/src/frontend.cpp")
    source.replace(
        '#include <array>\n',
        r"""#include "lb_scene.h"
#include <ctime>
#include <array>
""",
    )
    source.replace(
        'extern "C" int lb_pace_field_frame(void);   /* docs/513 */\n',
        r"""#include "lb_scroll.inc"
#include "lb_steps.inc"
extern "C" int lb_pace_field_frame(void);   /* docs/513 */
""",
    )
    source.replace(
        r"""        if (!(lb_hold & 2))
        SDL_UpdateTexture(presentation.textures[1], &lb_bot_src,
                          bottom_pixels,
                          bottom_width * sizeof(uint32_t));
""",
        r"""        pan.check(presentation);
        auto* field = smooth_field(bottom_pixels, lb_bot_src.w, lb_bot_src.h, lb_hold & 2);
        if (field)
        SDL_UpdateTexture(presentation.textures[1], &lb_bot_src,
                          field, bottom_width * sizeof(uint32_t));
""",
    )
    source.replace(
        r"""            if (!lb_hires_present_field(presentation, lb_only, lb_s))   /* docs/434 */
                lb_render_field(presentation, lb_only, lb_s, lb_gw, lb_ghh);   /* docs/382 */
""",
        r"""            if (!lb_hires_present_field(presentation, lb_only, lb_s)) {
                const bool cached=pan.valid;
                if (lb_theatre || !pan.primary(lb_only,lb_gw,lb_ghh,win_w,win_h)) {
                    // A display resize or failed target can cancel a prepared
                    // pan after the regular texture upload was skipped.
                    if (cached && pan.last_field && pan.width==int(bottom_width) && pan.height==lb_present_src_h[1]) {
                        const SDL_Rect src{0,0,pan.width,pan.height};
                        SDL_UpdateTexture(presentation.textures[1],&src,pan.last_field,4*pan.width);
                    }
                    pan.cancel();
                    lb_render_field(presentation, lb_only, lb_s, lb_gw, lb_ghh);
                }
            }
""",
    )
    source.replace(
        r"""        SDL_RenderPresent(renderer);
        ticks.swap += SDL_GetPerformanceCounter() - start;
        return ticks;
""",
        r"""        if(pan.valid && pan.held && pan.ready){
            // The world is still the same. Use the refreshed overlay on
            // the next camera step, without an out-of-phase duplicate.
            pan.pump();
        }else{
            SDL_RenderPresent(renderer);
            ++display_presents;
            pan.posted(false);
        }
        ticks.swap += SDL_GetPerformanceCounter() - start;
        return ticks;
""",
    )
    source.replace(
        '        const uint64_t phase0 = SDL_GetPerformanceCounter();\n',
        r"""        if(turbo_active || !lb_fast_pan())pan.cancel();
        pan.pump();
        const uint64_t phase0 = SDL_GetPerformanceCounter();
""",
    )
    source.replace(
        r"""        }
        /* docs/484: the composite at the wrap, its rows overlapped with
""",
        r"""            pan.sample();
        }
        /* docs/484: the composite at the wrap, its rows overlapped with
""",
    )
    source.replace(
        '                        scheduler_run_round();\n',
        r"""                        scheduler_run_round();
                        pan.sample();
""",
    )
    source.replace(
        '        // A real DS power-off is an application lifecycle request, not a\n',
        r"""        pan.pump();
        // A real DS power-off is an application lifecycle request, not a
""",
    )
    source.replace(
        '                const uint64_t lb_ptarget = lb_deadline + (lb_field ? lb_pair_l : 0u);\n',
        r"""                const uint64_t lb_ptarget = lb_deadline + (lb_field ? lb_pair_l : 0u);
                pan.budget(audio_queue.underruns.load(std::memory_order_relaxed),lb_q,lb_period);
""",
    )
    source.replace(
        r"""                const uint64_t lb_spin = frequency / 500u;  /* 2 ms */
                while (lb_now + lb_spin < lb_wait_to) {
                    SDL_Delay(1);
                    lb_now = SDL_GetPerformanceCounter();
                }
                while (lb_now < lb_wait_to)
                    lb_now = SDL_GetPerformanceCounter();
""",
        r"""                // Sleep to either the next pan or guest-frame deadline,
                // leaving a small scheduling margin instead of 2 ms of spin.
                const uint64_t slack = frequency / 5000u;
                while (lb_now < lb_wait_to) {
                    if (pan.next && pan.next <= lb_now) {
                        pan.pump();
                    } else {
                        const uint64_t due = pan.next ? std::min(lb_wait_to,pan.next) : lb_wait_to;
                        if (due > lb_now + slack) {
                            const uint64_t ns = (due-lb_now-slack)*1000000000ull/frequency;
                            const timespec ts = {time_t(ns/1000000000u), long(ns%1000000000u)};
                            nanosleep(&ts,nullptr);
                        }
                    }
                    lb_now = SDL_GetPerformanceCounter();
                }
""",
    )
    source.replace(
        '                lb_deadline = 0;\n',
        r"""                lb_deadline = 0;
                pan.period=0;
                pan.cancel();
""",
    )
    source.replace(
        '        if (!lb_wrap_inflight) {   /* docs/484: else done at the wrap */\n',
        r"""        pan.pump();
        if (!lb_wrap_inflight) {   /* docs/484: else done at the wrap */
""",
    )
    source.replace(
        '        ++fps_frames;\n',
        r"""        static unsigned previous_count=0;
        fps_frames+=presentation.separate || presentation.gl_top ? 1u : display_presents-previous_count;
        previous_count=display_presents;
""",
    )
    source.replace(
        '                std::to_string(fps).substr(0, 4) + " FPS";\n',
        '                std::to_string(fps).substr(0, fps>=100.0 ? 5 : 4) + " FPS";\n',
    )
    source.replace(
        'extern "C" int lb_comp_begin(int screen);   /* docs/484, gpu2d.cpp */\n',
        'extern "C" int lb_comp_begin(int screen);   /* docs/484, gpu2d.cpp */\n'
        'extern "C" int lb_picture_hold_ahead(void);\n',
    )
    source.replace(
        '                nds_gpu2d_invalidate_hd_frame();\n'
        '                lb_hires_prepare();   /* docs/434 */\n',
        '                static const uint32_t* lb_kept_px = nullptr;\n'
        '                static uint16_t lb_kept_w = 0;\n'
        '                static int lb_kept_screen = -1;\n'
        '                const bool lb_keep_field =\n'
        '                    lb_kept_px && lb_kept_screen == lb_comp_field_screen() &&\n'
        '                    (options.adaptive_screens &\n'
        '                     (lb_kept_screen ? NDS_ADAPTIVE_BOTTOM : NDS_ADAPTIVE_TOP)) &&\n'
        '                    lb_picture_hold_ahead() != 0;\n'
        '                if (!lb_keep_field) {\n'
        '                    nds_gpu2d_invalidate_hd_frame();\n'
        '                    lb_hires_prepare();   /* docs/434 */\n'
        '                }\n',
    )
    source.replace(
        '                    lb_wrap_inflight = lb_comp_begin(lb_fs) != 0;\n',
        '                    lb_wrap_inflight = lb_keep_field || lb_comp_begin(lb_fs) != 0;\n',
    )
    source.replace(
        '                    lb_px[lb_fs] = lb_comp_join(&lb_pw[lb_fs]);\n'
        '                    lb_w_ticks += SDL_GetPerformanceCounter() - lb_j0;\n',
        '                    if (lb_keep_field) {\n'
        '                        lb_px[lb_fs] = lb_kept_px;\n'
        '                        lb_pw[lb_fs] = lb_kept_w;\n'
        '                    } else {\n'
        '                        lb_px[lb_fs] = lb_comp_join(&lb_pw[lb_fs]);\n'
        '                    }\n'
        '                    lb_w_ticks += SDL_GetPerformanceCounter() - lb_j0;\n'
        '                    if (!lb_keep_field) {\n'
        '                        lb_kept_px = lb_px[lb_fs];\n'
        '                        lb_kept_w = lb_pw[lb_fs];\n'
        '                        lb_kept_screen = lb_fs;\n'
        '                    }\n',
    )
    source.replace(
        '                static int lb_late_run = 0;\n',
        '                static StepPacer lb_steps;\n',
    )
    source.replace(
        '                const bool lb_keep = lb_late && lb_pair && lb_late_run == 0 &&\n'
        '                    lb_now - lb_deadline < lb_period;\n'
        '                lb_late_run = lb_late ? lb_late_run + 1 : 0;\n'
        '                uint64_t lb_wait_to = lb_ptarget;\n'
        '                if (lb_deadline == 0 || (lb_late && !lb_keep) ||\n'
        '                    lb_short)\n'
        '                    lb_deadline = lb_wait_to = lb_now;   /* late: present now */\n',
        '                (void)lb_late;\n'
        '                const uint64_t lb_wait_to = lb_steps.wait_to(lb_now, lb_deadline, lb_ptarget, lb_period, lb_pair, lb_field, lb_short);\n',
    )
    source.write()

    # The renderer's textures and palettes are private to this file.
    renderer = Source(tree / "runner/src/gpu3d.cpp")
    hook = "void nds_gpu3d_start_frame() {"
    renderer.replace(hook, '#include "lb_scene.inc"\n\n' + hook)
    renderer.write()
