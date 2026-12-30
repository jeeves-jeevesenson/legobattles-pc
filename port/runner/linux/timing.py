"""Attach opt-in timing probes only to a staged Linux desktop runner."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    src = tree / "runner/src"
    main = Source(src / "main.cpp")
    front = Source(src / "frontend.cpp")
    gpu = Source(src / "gpu2d.cpp")
    overlay = Source(src / "lb_overlay.cpp")
    refresh = Source(src / "lb_refresh.inc")
    patches = Source(src / "lb_patches.cpp")
    for source in (main, front, overlay, gpu, patches):
        source.text = '#include "lb_frame_trace.h"\n' + source.text

    start = "        const int rc = nds_run_interactive_frontend(frontend_options);"
    main.replace(start, "        lb_trace::frames.start();\n" + start)
    flush = """        lb_stop_compositor();
        const bool save_ok = nds_io_flush_cartridge_save();
        const bool firmware_ok = nds_io_flush_firmware_save();
        write_coverage_manifest();"""
    main.replace(flush, flush + "\n        lb_trace::frames.finish();")

    # Count passes at the same point as the game's existing VBlank log.
    counter = "        if (t1_last && vb - t1_last > 2u) ++slow;"
    patches.replace(counter, '        lb_trace::frames.record("pass", vb);\n' + counter)

    # Record input categories together. No key codes, coordinates or text.
    event = "            if (lb_overlay_event(&event)) continue;"
    front.replace(event, """            if (lb_trace::frames.enabled() &&
                (event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_KEYDOWN))
                lb_trace::frames.record("press");
""" + event)
    emu = "            phase_emu_ticks += emu_ticks;"
    front.replace(emu, emu + """
            if (lb_trace::frames.enabled())
                lb_trace::frames.record("host", emu_ticks * 1000000 / frequency,
                                        lb_w_ticks * 1000000 / frequency, turbo_active);""")
    late = "                const bool lb_late = lb_deadline != 0 && lb_now > lb_ptarget;"
    front.replace(late, late + """
                if (lb_trace::frames.enabled() && lb_late)
                    lb_trace::frames.record("late", (lb_now - lb_ptarget) * 1000000 / frequency);""")
    # Only the measuring path takes the extra audio locks. The callback
    # does no extra work, and runs freely while the displays are updating.
    before = "        const PresentationTicks presentation_ticks = present_screens("
    front.replace(before, """        const bool trace_queue = lb_trace::frames.enabled() && audio && audio_started;
        struct QueueSample { uint32_t frames; uint64_t gaps; };
        const auto sample_queue = [&]() -> QueueSample {
            SDL_LockAudioDevice(audio);
            const QueueSample sample{audio_queue.count,
                audio_queue.underruns.load(std::memory_order_relaxed)};
            SDL_UnlockAudioDevice(audio);
            return sample;
        };
        const QueueSample at_draw = trace_queue ? sample_queue() : QueueSample{};
""" + before)
    after = "        if (!presentation_ticks.ok) {"
    front.replace(after, """        if (trace_queue) {
            const QueueSample after_draw = sample_queue();
            lb_trace::frames.record("draw_queue", at_draw.frames, after_draw.frames,
                                    after_draw.gaps - at_draw.gaps);
        }
""" + after)
    layout = Source(src / "lb_display.inc")
    dirty = "    if (!display_dirty) return;"
    layout.replace(dirty, dirty + """
    const auto layout_start = lb_trace::frames.enabled()
        ? lb_trace::Clock::now() : lb_trace::Clock::time_point{};""")
    controls = "}\n\nstatic void desktop_controls()"
    layout.replace(controls, """    if (lb_trace::frames.enabled())
        lb_trace::frames.record("layout", std::chrono::duration_cast<lb_trace::Micros>(
            lb_trace::Clock::now() - layout_start).count(), int(desktop_layout), dual_active);
""" + controls)
    upload = "        phase_upload_ticks += presentation_ticks.upload;"
    front.replace(upload, upload + """
        if (lb_trace::frames.enabled())
            lb_trace::frames.record("render", presentation_ticks.upload * 1000000 / frequency,
                                    presentation_ticks.draw * 1000000 / frequency, model_current);""")
    drain = "        audio_max_queue = std::max(audio_max_queue, queued);"
    front.replace(drain, drain + """
        if (lb_trace::frames.enabled() && audio) {
            const QueueSample drained = sample_queue();
            lb_trace::frames.record("audio", drained.frames, drained.gaps, audio_started);
        }""")

    # Main, extra motion, companion window and the alternate split path.
    front.replace("            SDL_RenderPresent(renderer);\n            ++display_presents;",
                  '            lb_trace::present("main", [&] { SDL_RenderPresent(renderer); });\n'
                  '            ++display_presents;')
    front.replace("        SDL_RenderPresent(renderer);\n        ticks.swap",
                  '        lb_trace::present("split", [&] { SDL_RenderPresent(renderer); });\n'
                  '        ticks.swap', count=2)
    overlay.replace("    SDL_RenderPresent(r);",
                    '    lb_trace::present("companion", [&] { SDL_RenderPresent(r); });')
    refresh.replace("        SDL_RenderPresent(ren);",
                    '        lb_trace::present("extra", [&] { SDL_RenderPresent(ren); });')
    skip = "        // Skip missed slots instead of queuing a burst after a long tick."
    refresh.replace(skip, skip + "\n        const int previous_stage = stage;")
    resize = "        int w = 0, h = 0;\n        if (SDL_GetRendererOutputSize(ren, &w, &h)"
    refresh.replace(resize, """        if (stage != previous_stage)
            lb_trace::frames.record("skipped", (stage - previous_stage) / gap);
""" + resize)
    budget = "        if (!period)\n            cancel();"
    refresh.replace(budget, """        if (!period && lb_trace::frames.enabled())
            lb_trace::frames.record("suspended", queued < 512,
                recover_until && SDL_GetTicks64() < recover_until, !lb_pace_pair_keep());
""" + budget)

    # Record actual geometry after map limits and rounding have been applied.
    # A wheel tick at a map boundary can leave the destination rect unchanged.
    rect = 'extern "C" void lb_overlay_set_field_rect(int x, int y, int w, int h,'
    overlay.replace(rect, 'extern "C" float lb_setting_hud_scale(void);\n' + rect)
    size = "    g_field_guest_h = guest_height > 0 ? guest_height : 192;"
    overlay.replace(size, size + """
    if (lb_trace::frames.enabled() && w > 0 && h > 0) {
        const float hud = lb_setting_hud_scale();
        const int scale = std::isfinite(hud) && hud > 0 && hud < 100 ? int(hud * 1000) : 0;
        lb_trace::frames.record("field_x", w, g_field_guest_w, scale);
        lb_trace::frames.record("field_y", h, g_field_guest_h, scale);
    }""")

    # Reuse the compositor's existing clock reads. Its worker overlaps the
    # frontend, so these intervals must never be added to host frame times.
    mark = "    g_lb_ctm[i] += std::chrono::duration<double, std::milli>(n - g_lb_ctl).count();"
    gpu.replace(mark, mark + """
    if (lb_trace::frames.enabled())
        lb_trace::frames.record("prep", i,
            std::chrono::duration_cast<lb_trace::Micros>(n - g_lb_ctl).count());""")
    rows = "    const auto lb_ct2 = std::chrono::steady_clock::now();"
    gpu.replace(rows, rows + """
    if (lb_trace::frames.enabled())
        lb_trace::frames.record("rows",
            std::chrono::duration_cast<lb_trace::Micros>(lb_ct2 - lb_ct1).count());""")

    for source in (main, front, gpu, overlay, refresh, patches, layout):
        source.write()
