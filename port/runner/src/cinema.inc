// Presentation only. Match the camera as a single translation. No colour
// blending, local image distortion, extrapolation or changes to movie timing.
extern "C" int lb_setting_movie_pixels(void);
extern "C" int lb_setting_movie_pans(void);
namespace cinema {
constexpr int W = 256, H = 144;
struct Offset {
    int x = 0, y = 0;
};
struct Picture {
    std::array<uint32_t, W * H> pixels;
    std::array<uint8_t, W * H> light;
    SDL_Texture *texture = nullptr;
    bool same(const uint32_t *src, int pitch) const {
        for (int y = 0; y < H; ++y)
            if (std::memcmp(src + y * pitch, pixels.data() + y * W, W * sizeof(uint32_t)))
                return false;
        return true;
    }
    bool upload(SDL_Renderer *r, const uint32_t *src, int pitch) {
        if (!texture) {
            texture = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);
            if (!texture)
                return false;
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
            SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest);
        }
        if (SDL_UpdateTexture(texture, nullptr, src, pitch * 4))
            return false;
        // Filter only the matching signal, keeping every displayed pixel intact.
        for (int y = 0; y < H; ++y) {
            std::memcpy(pixels.data() + y * W, src + y * pitch, W * sizeof(uint32_t));
            for (int x = 0; x < W; ++x) {
                auto luma = [](uint32_t v) { return 2 * ((v >> 8) & 255) + ((v >> 16) & 255) + (v & 255); };
                auto *p = src + y * pitch + x;
                int u = x + 1 < W, v = y + 1 < H ? pitch : 0;
                light[y * W + x] = (luma(*p) + luma(p[u]) + luma(p[v]) + luma(p[u + v])) >> 4;
            }
        }
        return true;
    }
};
struct Match {
    int still = 0, moved = 0, support = 0, oppose = 0, sectors = 0;
    Offset delta{};
};
static Match estimate(const uint8_t *a, const uint8_t *b) {
    Match m;
    constexpr int margin = 12, side = 24;
    // A sparse bounded search. Compare a fixed central area in both frames
    // so that moving the border out of view cannot improve a candidate.
    auto score = [&](int dx, int dy) {
        int s = 0;
        for (int y = margin; y < H - margin; y += 5)
            for (int x = side; x < W - side; x += 5) {
                int i = y * W + x;
                s += std::min(36, std::abs(int(a[i]) - int(b[i + dy * W + dx])));
            }
        return s;
    };
    int start = score(0, 0), best = start;
    if (start < 850)
        return m;
    // A coarse sweep handles rapid horizontal moves. Always include
    // the small odd displacements that can disappear on a stride of two.
    auto test = [&](int dx, int dy) {
        int s = score(dx, dy);
        if (s < best) {
            best = s;
            m.delta = {dx, dy};
        }
    };
    for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++)
            test(dx, dy);
    for (int dy = -margin; dy <= margin; dy += 2)
        for (int dx = -side; dx <= side; dx += 2)
            test(dx, dy);
    const Offset coarse = m.delta;
    for (int dy = std::max(-margin, coarse.y - 1); dy <= std::min(margin, coarse.y + 1); ++dy)
        for (int dx = std::max(-side, coarse.x - 1); dx <= std::min(side, coarse.x + 1); ++dx)
            test(dx, dy);
    if (best * 100 > start * 91 || best == start)
        return {};
    // Confirm on a denser grid. A moving hand on a fixed background,
    // a cut, a flash, or a logo in one corner must not pull the frame.
    int shift = m.delta.y * W + m.delta.x;
    for (int by = 0; by < 4; by++)
        for (int bx = 0; bx < 8; bx++) {
            int s = 0, t = 0;
            for (int y = 0; y < 10; ++y)
                for (int x = 0; x < 10; ++x) {
                    int i = (margin + 30 * by + 3 * y) * W + side + 26 * bx + x * 26 / 10;
                    s += std::min(48, std::abs(int(a[i]) - int(b[i])));
                    t += std::min(48, std::abs(int(a[i]) - int(b[i + shift])));
                }
            m.still += s;
            m.moved += t;
            if (s > t + 60 && t * 10 < s * 9) {
                ++m.support;
                m.sectors |= 1 << ((by / 2) * 2 + bx / 4);
            } else if (t > s + 65 && t * 9 > s * 10)
                ++m.oppose;
        }
    return m;
}
static bool credible(const Match &m, Offset prior = {}) {
    // Some fast continuous camera moves cross a brighter part of
    // the scene. Allow extra residual error only when at least 3/4
    // of the blocks agree and the preceding motion points the same way.
    const int length = prior.x * prior.x + prior.y * prior.y;
    const int dot = prior.x * m.delta.x + prior.y * m.delta.y;
    const int cross = std::abs(prior.x * m.delta.y - prior.y * m.delta.x);
    const bool steady = length >= 9 && dot > 0 && cross * 3 <= dot &&
                        dot <= 2 * length && dot * 3 >= length;
    const bool strong = steady && m.support >= 24 && m.oppose <= 2 && m.moved * 10 < m.still * 7;
    if (m.sectors != 15 || m.moved * 100 >= m.still * 80 || m.moved >= (strong ? 42000 : 35000))
        return false;
    if (m.support >= 9 && m.oppose <= 4)
        return true;
    return steady && m.support >= 18 && m.oppose <= 10 && m.oppose * 5 <= m.support * 3;
}
struct Player {
    Picture slot[2];
    int latest = 0, phase = 4, age = 0;
    uint64_t tick = 0;
    Offset delta{};
    bool valid = false;
    void reset() {
        valid = false;
        phase = 4;
        delta = {};
        age = 0;
    }
    void release() {
        reset();
        for (auto &s : slot) {
            if (s.texture)
                SDL_DestroyTexture(s.texture);
            s.texture = nullptr;
        }
    }
    bool draw(SDL_Renderer *r, const SDL_Rect &film, const uint32_t *top, int pitch) {
        static const bool trace = std::getenv("LB_MOVIE_STATS") != nullptr;
        const auto *src = top + 24 * pitch;
        const int scale = film.w / W;
        const bool smooth =
            scale >= 2 && lb_setting_movie_pans() && !perf_turbo && !(bus_read_u32(0x021519f0u) & 7u);
        const uint64_t now = SDL_GetTicks64();
        if (!valid || !slot[latest].same(src, pitch)) {
            const auto t0 = SDL_GetPerformanceCounter();
            const int fresh = 1 - latest;
            if (!slot[fresh].upload(r, src, pitch)) {
                reset();
                return false;
            }
            Match m;
            if (valid && smooth && age >= 3 && age <= 6 && now - tick >= 35 && now - tick <= 115)
                m = estimate(slot[latest].light.data(), slot[fresh].light.data());
            delta = credible(m, delta) ? m.delta : Offset{};
            phase = (delta.x || delta.y) ? 1 : 4;
            if (trace) {
                double us = (SDL_GetPerformanceCounter() - t0) * 1.e6 / SDL_GetPerformanceFrequency();
                std::fprintf(stderr, "[cinema] %u %d %d %d %d %d %d %d %d %d %.1f\n",
                             bus_read_u32(0x02151a14u), age, m.delta.x, m.delta.y, m.still, m.moved,
                             m.support, m.oppose, m.sectors, phase, us);
            }
            latest = fresh;
            tick = now;
            age = 1;
            valid = true;
        } else {
            age = std::min(10, age + 1);
            if (phase < 4)
                ++phase;
        }
        if (!smooth || now - tick > 90) {
            phase = 4;
            delta = {};
        } else if (now - tick > 60) {
            phase = 4;
        }
        int x = std::lround((phase - 4) * delta.x * scale / 4.0);
        int y = std::lround((phase - 4) * delta.y * scale / 4.0);
        auto *tex = slot[latest].texture;
        if (!x && !y) {
            if (SDL_RenderCopy(r, tex, nullptr, &film))
                return false;
        } else {
            // Both textures move rigidly. The old frame only supplies the
            // narrow strip that is still entering/leaving at the boundary.
            SDL_Rect old = film, cur = film, prior{};
            bool clipped = SDL_RenderIsClipEnabled(r);
            if (clipped)
                SDL_RenderGetClipRect(r, &prior);
            old.x += delta.x * scale + x;
            old.y += delta.y * scale + y;
            cur.x += x;
            cur.y += y;
            int err = SDL_RenderSetClipRect(r, &film);
            if (!err) {
                // Diagonal movement leaves two little corners outside both
                // frames. Clamp the closest edge along the shorter axis
                // instead of flashing an unrelated patch of the unshifted image.
                if (x && y) {
                    auto extend = [&](SDL_Texture *t, SDL_Rect d) {
                        SDL_Rect source{0, 0, W, H};
                        if (std::abs(delta.x) >= std::abs(delta.y)) {
                            int gap = d.y - film.y;
                            if (!gap)
                                return 0;
                            source.h = 1;
                            if (gap < 0)
                                source.y = H - 1;
                            d.y = gap > 0 ? film.y : d.y + d.h;
                            d.h = std::abs(gap);
                        } else {
                            int gap = d.x - film.x;
                            if (!gap)
                                return 0;
                            source.w = 1;
                            if (gap < 0)
                                source.x = W - 1;
                            d.x = gap > 0 ? film.x : d.x + d.w;
                            d.w = std::abs(gap);
                        }
                        return SDL_RenderCopy(r, t, &source, &d);
                    };
                    err |= extend(slot[1 - latest].texture, old);
                    err |= extend(tex, cur);
                }
                err |= SDL_RenderCopy(r, slot[1 - latest].texture, nullptr, &old);
                err |= SDL_RenderCopy(r, tex, nullptr, &cur);
            }
            err |= SDL_RenderSetClipRect(r, clipped ? &prior : nullptr);
            if (err)
                return false;
            ++perf_generated;
        }
        return true;
    }
};
static Player player;
} // namespace cinema
