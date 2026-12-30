#ifndef LB_SMOOTH_INC
#define LB_SMOOTH_INC

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>

struct SmoothMeter {
    std::atomic<std::uint64_t> gap_count{0};
    std::atomic<std::uint64_t> longest_gap_frames{0};
    std::uint64_t open_gap_frames = 0;

    bool has_picture = false;
    std::uint64_t last_picture = 0;
    std::uint64_t pictures = 0;
    std::uint64_t late_pictures = 0;
    std::uint64_t longest_picture_ticks = 0;

    bool has_period_start = false;
    std::uint64_t period_start = 0;

    void callback(std::uint32_t missing, std::uint32_t requested, bool started) {
        (void)requested;
        if (!started || missing == 0) {
            open_gap_frames = 0;
            return;
        }
        if (open_gap_frames == 0) {
            gap_count.fetch_add(1, std::memory_order_relaxed);
        }
        open_gap_frames += missing;
        std::uint64_t prev = longest_gap_frames.load(std::memory_order_relaxed);
        while (open_gap_frames > prev &&
               !longest_gap_frames.compare_exchange_weak(
                   prev, open_gap_frames, std::memory_order_relaxed)) {
        }
    }

    void picture(std::uint64_t now, std::uint64_t frequency) {
        if (!has_picture) {
            last_picture = now;
            has_picture = true;
            return;
        }
        const std::uint64_t interval = now >= last_picture ? now - last_picture : 0;
        last_picture = now;
        ++pictures;
        if (frequency > 0 && interval > frequency / 40) {
            ++late_pictures;
        }
        longest_picture_ticks = std::max(longest_picture_ticks, interval);
    }

    bool due(std::uint64_t now, std::uint64_t frequency) {
        if (!has_period_start) {
            period_start = now;
            has_period_start = true;
            return false;
        }
        if (frequency == 0 || now < period_start) {
            return false;
        }
        if ((now - period_start) / frequency >= 30) {
            period_start = now;
            return true;
        }
        return false;
    }

    static std::uint64_t to_ms(std::uint64_t count, std::uint64_t rate) {
        if (rate == 0) {
            return 0;
        }
        const std::uint64_t secs = count / rate;
        const std::uint64_t rem = count % rate;
        std::uint64_t frac_ms = 0;
        if (rate <= static_cast<std::uint64_t>(-1) / 1001) {
            frac_ms = (rem * 1000 + rate / 2) / rate;
        } else {
            const double ms =
                (static_cast<double>(rem) * 1000.0) / static_cast<double>(rate);
            frac_ms = static_cast<std::uint64_t>(ms + 0.5);
        }
        return secs * 1000 + frac_ms;
    }

    int line(char* out, std::size_t size, std::uint32_t audio_rate, std::uint64_t frequency) {
        const std::uint64_t gaps = gap_count.exchange(0, std::memory_order_relaxed);
        const std::uint64_t longest_gap =
            longest_gap_frames.exchange(0, std::memory_order_relaxed);
        const std::uint64_t pic_count = pictures;
        const std::uint64_t late_count = late_pictures;
        const std::uint64_t longest_pic = longest_picture_ticks;
        pictures = 0;
        late_pictures = 0;
        longest_picture_ticks = 0;

        const std::uint64_t gap_ms = to_ms(longest_gap, audio_rate);
        const std::uint64_t pic_ms = to_ms(longest_pic, frequency);
        return std::snprintf(
            out, size,
            "[lb_smooth] audio gaps %llu, longest %llu ms; pictures %llu, late %llu, longest %llu ms\n",
            static_cast<unsigned long long>(gaps),
            static_cast<unsigned long long>(gap_ms),
            static_cast<unsigned long long>(pic_count),
            static_cast<unsigned long long>(late_count),
            static_cast<unsigned long long>(pic_ms));
    }
};

#endif
