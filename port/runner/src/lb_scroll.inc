// The game's map moves in 30 Hz steps. For a measured, small pan with
// agreeing frames, fill intermediate positions before the next full
// frame. Never blend textures or run extra simulation. Keep buttons fixed.
extern "C" int lb_smooth_scroll();
extern "C" int lb_shown_cam(int*, int*);
extern "C" uint8_t qol_ui[1024][2048];
#include "lb_motion.inc"
#include "lb_refresh.inc"
static const uint32_t* smooth_field(const uint32_t* src, int w, int h, bool hold) {
    static int width = 0, height = 0, ox = 0, oy = 0;
    static std::vector<uint32_t> prev, mid;
    static bool pending = false;
    static const bool log = std::getenv("LB_SCROLL_LOG") != nullptr;
    const bool restore = pan.restore && hold && w == width && h == height;
    auto native = hold ? (restore ? prev.data() : nullptr) : src;
    pan.restore = false;
    int x, y, a, b, c, d, hw, hh, n;
    const uint32_t* hi = nullptr;
    if (!src || w <= 256 || w > 2048 || h < 192 || h > 1024 || !lb_smooth_scroll() || perf_turbo ||
        !lb_pace_pair_keep() || !lb_shown_cam(&x, &y) || lb_marquee_get(&a, &b, &c, &d) ||
        nds_gpu2d_hi_frame(&hi, &hw, &hh, &n)) {
        if (pending && w == width && h == height && hold)
            native = prev.data();
        motion.reset();
        width = 0;
        pending = false;
        pan.cancel();
        return native;
    }
    if (hold) {
        if (pan.valid && !pan.held && w == width && h == height) {
            pan.held = true;
            pan.restore = true;
            return nullptr;
        }
        pan.cancel();
        bool paint = pending && w == width && h == height;
        pending = false;
        return paint ? prev.data() : native;
    }
    pan.cancel();
    x -= lb_shown_band_x();
    y -= lb_shown_band_y();
    const int dx = x - ox, dy = y - oy;
    pending = false;
    moving_count = 0;
    if (pan.allow)
        motion.collect(src, w, h, x, y,
                       w == width && h == height && abs(dx) <= 16 && abs(dy) <= 16);
    else
        motion.reset();
    if (!dx && !dy && !motion.items.empty())
        pan.prepare(src, prev.data(), w, h, 0, 0);
    if (w == width && h == height &&
        ((dx || dy) && (!motion.items.empty() || abs(dx) >= 2 || abs(dy) >= 2)) && abs(dx) <= 16 &&
        abs(dy) <= 16) {
        // Reject cuts, discontinuities, stale camera tags and non-scrolling
        // views. Compare the same terrain in the two completed pictures.
        int ok = 0, still = 0, total = 0;
        for (int j = 18; j < h - 18; j += 17)
            for (int i = 18; i < w - 18; i += 19) {
                const int k = j * w + i;
                ++total;
                ok += prev[k + dy * w + dx] == src[k];
                still += prev[k] == src[k];
            }
        if (log)
            std::fprintf(stderr, "[scroll] %d,%d match=%d still=%d total=%d\n", dx, dy, ok, still,
                         total);
        if (ok * 100 > total * 64 && ok > still + total / 60) {
            if (!pan.prepare(src, prev.data(), w, h, dx, dy)) {
                int mx = dx / 2, my = dy / 2;
                mid.resize(w * h);
                // Only the outgoing edge uses the old frame. For covered pixels
                // use the unoccluded world at the same location from the other
                // frame. Interior samples always use the current fog state.
                for (int j = 0; j < h; j++) {
                    auto* dest = mid.data() + w * j;
                    const auto* mask = qol_ui[j];
                    int sy = j - my, py = j + dy - my;
                    const int left = std::max(0, mx), end = std::min(w, w + mx);
                    if (sy < 0 || sy >= h) {
                        for (int i = 0; i < w; i++)
                            dest[i] = mask[i] ? src[j * w + i]
                                              : prev[py * w + std::clamp(i + dx - mx, 0, w - 1)];
                        continue;
                    }
                    const auto* from = src + sy * w;
                    for (int i = 0; i < left; i++)
                        dest[i] = mask[i] ? src[j * w + i]
                                          : prev[std::clamp(py, 0, h - 1) * w + i + dx - mx];
                    for (int i = end; i < w; i++)
                        dest[i] = mask[i] ? src[j * w + i]
                                          : prev[std::clamp(py, 0, h - 1) * w + i + dx - mx];
                    const auto* m2 = qol_ui[sy];
                    if (!std::memchr(mask, 1, w) && !std::memchr(m2, 1, w)) {
                        std::memcpy(dest + left, from + left - mx, 4 * (end - left));
                        continue;
                    }
                    for (int i = left; i < end; i++) {
                        int px = i + dx - mx;
                        dest[i] = mask[i]       ? src[j * w + i]
                                  : !m2[i - mx] ? from[i - mx]
                                  : ((unsigned)px < (unsigned)w && (unsigned)py < (unsigned)h &&
                                     !pan.ui[py * w + px])
                                      ? prev[py * w + px]
                                      : src[j * w + i];
                    }
                }
                ++perf_generated;
                pending = true;
            }
        }
    }
    ox = x;
    oy = y;
    width = w;
    height = h;
    pan.remember(w, h);
    prev.assign(src, src + w * h);
    if (pan.valid) {
        pan.restore = true;
        pan.last_field = prev.data();
        return nullptr;
    }
    return pending ? mid.data() : src;
}
