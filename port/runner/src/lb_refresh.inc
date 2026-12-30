// Display-only camera interpolation. This module runs on the SDL thread.
// Every accepted pair yields a cached world and stationary HUD. Intermediate
// positions reuse both textures and the last ImGui draw lists. No emulation,
// touch, audio, or overlay update is called by these extra presentations.
extern "C" int lb_fast_pan();
extern "C" int lb_redraw_overlay(SDL_Renderer*, int, int);
static unsigned display_presents = 0;
extern "C" unsigned lb_display_presents() { return display_presents; }
struct PanDisplay {
    SDL_Window* window = nullptr;
    SDL_Renderer* ren = nullptr;
    SDL_Texture* atlas = nullptr;
    SDL_Texture* scaled = nullptr;
    SDL_Rect dst{};
    int width = 0, height = 0, k = 0, dx = 0, dy = 0, ww = 0, wh = 0;
    int display = -2, hz = 0, stage = 0, steps = 0, gap = 1, begin = 1;
    DisplayCadence cadence;
    unsigned calls = 0;
    uint64_t next = 0, clock = 0, period = 0, video_check = 0;
    bool valid = false, allow = false, held = false, ready = false, restore = false;
    bool log = std::getenv("LB_PAN_TRACE") != nullptr;
    const uint32_t* last_field = nullptr;
    uint64_t last_underruns = 0, recover_until = 0;
    void budget(uint64_t underruns, double queued, uint64_t frame_period) {
        // Protect audio and simulation first. A dropout during a layout
        // change gives the main loop three seconds to catch up at 60.
        if (underruns != last_underruns) {
            last_underruns = underruns;
            recover_until = SDL_GetTicks64() + 3000;
        }
        period = lb_pace_pair_keep() && queued >= 512 &&
                         (!recover_until || SDL_GetTicks64() >= recover_until)
                     ? frame_period
                     : 0;
        if (!period)
            cancel();
    }
    std::vector<uint8_t> ui;
    std::vector<uint32_t> pixels;
    struct Band {
        int src_y, dst_y, count;
    };
    std::vector<Band> bands;
    static constexpr int pad = 16;
    void cancel() {
        next = 0;
        valid = false;
        ready = false;
    }
    void check(FrontendPresentation& p) {
        pump();
        allow = false;
        if (!lb_fast_pan() || !lb_smooth_scroll() || perf_turbo || p.gl_top || p.separate ||
            !lb_setting_enhanced() || p.sample_targets[1]) {
            cancel();
            return;
        }
        window = p.windows[0];
        auto* r = p.renderers[0];
        const uint64_t t = SDL_GetTicks64();
        if (ren != r || t >= video_check) {
            if (ren != r) {
                ren = r;
                atlas = scaled = nullptr;
                cancel();
            }
            video_check = t + 500;
            SDL_DisplayMode mode{};
            SDL_RendererInfo info{};
            int d = SDL_GetWindowDisplayIndex(window);
            int rate = d >= 0 && !SDL_GetCurrentDisplayMode(d, &mode) ? mode.refresh_rate : 0;
            // Only the isolated renderer benchmark supplies this override.
            if (log && std::getenv("LB_PAN_TEST_HZ"))
                rate = std::atoi(std::getenv("LB_PAN_TEST_HZ"));
            if (SDL_GetRendererInfo(r, &info) || !(info.flags & SDL_RENDERER_ACCELERATED) ||
                !SDL_RenderTargetSupported(r))
                rate = 0;
            if (d != display || rate != hz) {
                display = d;
                hz = rate;
                cadence.screen(hz);
                cancel();
                if (log)
                    std::fprintf(stderr, "[pan-mode] display=%d hz=%d renderer=%s\n", d, hz,
                                 info.name ? info.name : "?");
            }
        }
        allow = (hz >= 90 || (hz >= 50 && mv_enabled())) && period > 0 &&
                !(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);
        if (!allow)
            cancel();
    }
    bool make(int w, int h, int scale) {
        if (w == width && h == height && k == scale && atlas && scaled)
            return true;
        if (atlas)
            SDL_DestroyTexture(atlas);
        if (scaled)
            SDL_DestroyTexture(scaled);
        width = w;
        height = h;
        k = scale;
        atlas = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                  w + 2 * pad, 2 * h + 2 * pad + MotionLayers::rows);
        scaled = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w * k,
                                   h * k);
        if (!atlas || !scaled)
            return false;
        SDL_SetTextureScaleMode(atlas, SDL_ScaleModeNearest);
        SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(scaled, SDL_ScaleModeLinear);
        SDL_SetTextureBlendMode(scaled, SDL_BLENDMODE_NONE);
        return true;
    }
    void remember(int w, int h) {
        ui.resize(w * h);
        for (int y = 0; y < h; ++y)
            std::memcpy(ui.data() + y * w, qol_ui[y], w);
    }
    bool prepare(const uint32_t* src, const uint32_t* prev, int w, int h, int x, int y) {
        if (!allow || ((x || y) && (hz < 90 || !mv_fast()) && motion.items.empty()) ||
            ui.size() != size_t(w * h) || !prev || !src ||
            SDL_GetRendererOutputSize(ren, &ww, &wh) != 0 || ww < 1 || wh < 1)
            return false;
        // Integer prescale first, as in the sharp path. The two planes can
        // then move relative to one another by less than one guest pixel.
        int scale =
            std::clamp((int)std::ceil(std::min(ww / double(w), wh / double(h)) - .01), 1, 6);
        if (1LL * w * h * scale * scale > 11000000 || !make(w, h, scale))
            return false;
        dx = x;
        dy = y;
        const int pitch = w + 2 * pad;
        pixels.resize(pitch * (2 * h + 2 * pad + MotionLayers::rows));
        int used = h + 2 * pad, first = 0;
        bands.clear();
        if (!dx && !dy) {
            // No camera displacement. The field and HUD can stay in one
            // plane; avoid touching 1M background pixels on the CPU.
            const SDL_Rect field{pad, pad, w, h};
            if (SDL_UpdateTexture(atlas, &field, src, w * 4))
                return false;
            first = used;
        } else
            for (int j = -pad; j < h + pad; j++) {
                auto* row = pixels.data() + (j + pad) * pitch + pad;
                int py = j + dy;
                const bool in = j >= 0 && j < h;
                auto* mask = in ? qol_ui[j] : nullptr;

                auto* current = src + std::clamp(j, 0, h - 1) * w;
                auto* old = prev + std::clamp(py, 0, h - 1) * w;
                auto* was_ui = ui.data() + std::clamp(py, 0, h - 1) * w;
                // Only outgoing edges and pixels obscured by the HUD may look
                // back. If the old HUD also covers that pixel, extend the nearest
                // clear current sample instead of leaving a trailing button.
                auto fallback = [&](int i) {
                    int px = i + dx;
                    if ((unsigned)px < (unsigned)w && (unsigned)py < (unsigned)h && !was_ui[px])
                        return old[px] | 0xff000000u;
                    int s = std::clamp(i, 0, w - 1);
                    const auto* m = qol_ui[std::clamp(j, 0, h - 1)];
                    if (m[s]) {
                        for (int l = 1; l <= pad; ++l) {
                            if (s >= l && !m[s - l])
                                return current[s - l] | 0xff000000u;
                            if (s + l < w && !m[s + l])
                                return current[s + l] | 0xff000000u;
                        }
                        return 0xff000000u;
                    }
                    return current[s] | 0xff000000u;
                };
                if (!in) {
                    for (int i = -pad; i < w + pad; i++)
                        row[i] = fallback(i);
                    continue;
                }
                for (int i = -pad; i < 0; i++)
                    row[i] = fallback(i);
                for (int i = w; i < w + pad; i++)
                    row[i] = fallback(i);
                if (!std::memchr(mask, 1, w)) {

                    for (int i = 0; i < w; i++)
                        row[i] = current[i] | 0xff000000u;
                } else {
                    if (bands.empty() || bands.back().dst_y + bands.back().count != j)
                        bands.push_back(Band{used, j, 0});
                    ++bands.back().count;
                    auto* hud = pixels.data() + used++ * pitch;
                    for (int i = 0; i < w; i++) {
                        row[i] = mask[i] ? fallback(i) : current[i] | 0xff000000u;
                        hud[i] = mask[i] ? current[i] | 0xff000000u : 0;
                    }
                }
            }
        if (!motion.pack(pixels.data(), pitch, pad, h, used, src, w))
            return false;
        const SDL_Rect update{0, first, pitch, used - first};
        if (update.h && SDL_UpdateTexture(atlas, &update, &pixels[first * pitch], pitch * 4))
            return false;
        valid = true;
        held = false;
        moving_count = motion.items.size();
        const int limit =
            std::max(2, std::max(motion.travel, std::max(std::abs(dx), std::abs(dy))) * k);
        if (mv_fast()) {
            begin = cadence.first();
            steps = cadence.steps;
            gap = cadence.gap;
            // Avoid presenting identical positions on slow starts and stops.
            if (limit * gap < steps) {
                steps = limit;
                gap = 1;
                begin = 1;
            }
        } else {
            steps = 2;
            gap = 1;
            begin = 1;
        }

        return true;
    }
    bool draw(int pos) {
        // Move exactly the measured displacement over this pair. Never
        // extrapolate through a cut, an unseen area or a stationary scene.
        int sx = std::lround(dx * k * double(steps - pos) / steps);
        int sy = std::lround(dy * k * double(steps - pos) / steps);
        SDL_Rect world{0, 0, width + 2 * pad, height + 2 * pad};
        SDL_Rect scroll{sx - pad * k, sy - pad * k, world.w * k, world.h * k};
        if (SDL_SetRenderTarget(ren, scaled))
            return false;
        int err = SDL_RenderCopy(ren, atlas, &world, &scroll);
        err |= motion.draw(ren, atlas, k, sx, sy, pos, steps);
        for (const Band& b : bands) {
            SDL_Rect ui_src{0, b.src_y, width, b.count};
            SDL_Rect ui_dst{0, b.dst_y * k, width * k, b.count * k};
            err |= SDL_RenderCopy(ren, atlas, &ui_src, &ui_dst);
        }
        err |= SDL_SetRenderTarget(ren, nullptr);
        err |= SDL_RenderCopy(ren, scaled, nullptr, &dst);
        return err == 0;
    }
    bool primary(const SDL_Rect& d, int w, int h, int outw, int outh) {
        if (!valid || width != w || height != h || ww != outw || wh != outh) {
            cancel();
            return false;
        }
        dst = d;
        if (held && ready) {
            // A missed deadline may cancel the last sample. In that case
            // upload the actual field through the normal fallback.
            if (!next && stage + gap <= steps) {
                cancel();
                return false;
            }
            return true;
        }
        if (held) {
            cancel();
            return false;
        }
        stage = begin;
        ready = draw(stage);
        if (!ready)
            cancel();
        return ready;
    }
    void posted(bool extra) {
        if (!ready)
            return;
        auto t = SDL_GetPerformanceCounter();
        if (stage < steps)
            ++perf_generated;
        if (extra)
            ++display_presents;
        if (log)
            std::fprintf(stderr, "[pan] %llu %d/%d %d,%d %s\n",
                         (unsigned long long)(t * 1000000.0 / SDL_GetPerformanceFrequency()), stage,
                         steps, dx, dy, extra ? "extra" : "base");
        if (stage + gap <= steps) {
            if (!extra)
                clock = t;
            next = clock + period * 2 * (stage + gap - 1) / steps -
                   SDL_GetPerformanceFrequency() / 3500;
        } else
            next = 0;
    }
    void pump() {
        if (!next)
            return;
        uint64_t t = SDL_GetPerformanceCounter();
        if (t < next)
            return;
        next = 0;
        if (t > clock + period * 19 / 10 || perf_turbo || !valid || !ready) {
            cancel();
            return;
        }
        // Skip missed slots instead of queuing a burst after a long tick.
        while (stage + 2 * gap <= steps &&
               t > clock + period * (2 * (stage + gap - 1) + gap) / steps)
            stage += gap;
        int w = 0, h = 0;
        if (SDL_GetRendererOutputSize(ren, &w, &h) != 0 || w != ww || h != wh ||
            SDL_GetRenderTarget(ren) || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)) {
            cancel();
            return;
        }
        SDL_SetRenderDrawColor(ren, 20, 20, 20, 255);
        SDL_RenderClear(ren);
        if (!draw(stage += gap) || !lb_redraw_overlay(ren, w, h)) {
            cancel();
            return;
        }
        SDL_RenderPresent(ren);
        posted(true);
    }
    void sample() {
        if (next && !(++calls & 15u))
            pump();
    }
};
static PanDisplay pan;
