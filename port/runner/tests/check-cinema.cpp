// Standalone regression test. Uses synthetic patterns, no game or profile.
#include <SDL.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
static int perf_generated;
static bool perf_turbo;
static unsigned bus_read_u32(unsigned) { return 0; }
extern "C" int lb_setting_movie_pans() { return 1; }
extern "C" int lb_setting_movie_pixels() { return 1; }
#include "cinema.inc"

// SDL 2.32.4 shifts the sampling when its software renderer clips a scaled
// copy. Ask it with a plain copy first: pixels drawn by the film code can only
// be compared where SDL itself draws them exactly.
static bool sdl_clips_exactly() {
    constexpr int w = 256, h = 144;
    std::vector<uint32_t> src(w * h);
    for (int i = 0; i < w * h; i++) src[i] = 0xff000000u | (i * 2654435761u >> 8);
    auto *s = SDL_CreateRGBSurfaceWithFormat(0, 1100, 630, 32, SDL_PIXELFORMAT_ARGB8888);
    auto *r = SDL_CreateSoftwareRenderer(s);
    auto *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    assert(s && r && t);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(t, SDL_ScaleModeNearest);
    SDL_UpdateTexture(t, nullptr, src.data(), w * 4);
    const SDL_Rect film{10, 20, w * 4, h * 4};
    bool exact = true;
    for (int k = 1; k < 4; k++) {
        const int ox = -4 * k, oy = 2 * k;
        const SDL_Rect at{film.x + ox, film.y + oy, film.w, film.h};
        SDL_RenderSetClipRect(r, &film);
        SDL_RenderCopy(r, t, nullptr, &at);
        SDL_RenderPresent(r);
        for (int y = std::max(0, oy); y < film.h; y++)
            for (int x = 0; x < film.w + ox; x++)
                exact &= ((uint32_t *)s->pixels)[(film.y + y) * s->pitch / 4 + film.x + x] ==
                         src[(y - oy) / 4 * w + (x - ox) / 4];
    }
    SDL_DestroyTexture(t);
    SDL_DestroyRenderer(r);
    SDL_FreeSurface(s);
    return exact;
}

int main() {
    using namespace cinema;
    std::mt19937 rand(14045);
    std::array<uint8_t, W * H> a{}, b{}, c{};
    for (auto &v : c)
        v = rand() % 240;
    for (int y = 1; y < H - 1; y++)
        for (int x = 1; x < W - 1; ++x) {
            int i = y * W + x;
            int s = 0;
            for (int j = -1; j <= 1; j++)
                for (int u = -1; u <= 1; u++)
                    s += c[i + j * W + u];
            a[i] = s / 9;
            if (x == 60 || y == 76 || x == y || x == 220 - y)
                a[i] = 250;
        }
    auto moved = [&](int dx, int dy) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                b[y * W + x] = a[std::clamp(y - dy, 0, H - 1) * W + std::clamp(x - dx, 0, W - 1)];
    };
    assert(!credible(estimate(a.data(), a.data())));
    assert(!credible(estimate(a.data(), c.data())));
    for (int j = 0; j < 100; j++) {
        for (auto &v : c)
            v = rand() % 256;
        assert(!credible(estimate(a.data(), c.data())));
        moved((rand() % 24) - 12, (rand() % 20) - 10);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if (x < 70 || x >= 180 || y < 28 || y >= 116)
                    b[y * W + x] = a[y * W + x];
        assert(!credible(estimate(a.data(), b.data())));
    }
    // A strong pan can survive a brief change in brightness. It must
    // not start cold, reverse direction or cross an uncorroborated cut.
    Match pan{63000, 40800, 27, 1, 15, {-3, 7}};
    assert(credible(pan, {-4, 7}));
    assert(!credible(pan));
    assert(!credible(pan, {4, -7}));
    pan.moved = 43000;
    assert(!credible(pan, {-4, 7}));
    pan.moved = 40000;
    pan.sectors = 7;
    assert(!credible(pan, {-4, 7}));
    int tested = 0, good = 0;
    for (int dy = -12; dy <= 12; dy++)
        for (int dx = -24; dx <= 24; dx++) {
            if (!dx && !dy)
                continue;
            moved(dx, dy);
            auto m = estimate(a.data(), b.data());
            ++tested;
            if (credible(m)) {
                assert(m.delta.x == dx && m.delta.y == dy);
                ++good;
            }
        }
    std::printf("Translated frames %d/%d. No incorrect shifts. Rejected static image, 101 cuts and 100 "
                "partial motion tests.\n",
                good, tested);
    assert(good > tested * 99 / 100);
    const bool exact = sdl_clips_exactly();
    SDL_Rect f{10, 20, W * 4, H * 4};
    auto *s = SDL_CreateRGBSurfaceWithFormat(0, 1100, 630, 32, SDL_PIXELFORMAT_ARGB8888);
    auto *r = SDL_CreateSoftwareRenderer(s);
    assert(s && r);
    std::vector<uint32_t> frame(W * 192, 0xff101010u);
    auto show = [&](const auto &pic) {
        for (int i = 0; i < W * H; i++)
            frame[i + 24 * W] = 0xff000000u | pic[i] * 0x10101u;
        assert(player.draw(r, f, frame.data(), W));
        SDL_RenderPresent(r);
    };
    for (int t = 0; t < 4; t++)
        show(a);
    moved(4, -2);
    player.tick = SDL_GetTicks64() - 60;
    for (int t = 1; t <= 4; t++) {
        // The film code gives up a move after 60 ms. A busy machine must not fail here.
        if (t > 1) player.tick = SDL_GetTicks64();
        show(b);
        assert(player.phase == t);
        int ox = (t - 4) * 4, oy = (t - 4) * -2;
        for (int y = 0; y < f.h; y++)
            for (int x = 0; x < f.w; x++) {
                int ix = x - ox, iy = y - oy;
                auto raw = ((uint32_t *)s->pixels)[(f.y + y) * s->pitch / 4 + x + f.x];
                assert((raw >> 24) == 255);
                if (ix < 0 || iy < 0 || ix >= f.w || iy >= f.h)
                    continue;
                auto v = ((uint32_t *)s->pixels)[(f.y + y) * s->pitch / 4 + x + f.x];
                if (exact || t == 4) // the last picture is neither moved nor clipped
                    assert((v & 0xffffff) == b[(iy / 4) * W + (ix / 4)] * 0x10101u);
            }
    }
    assert(perf_generated == 3);
    player.release();
    SDL_DestroyRenderer(r);
    SDL_FreeSurface(s);
    std::puts(exact ? "All four positions keep exact pixel colours, line shape and thickness."
                    : "Colours compared in the resting picture only: this SDL does not clip a scaled copy exactly.");
}
