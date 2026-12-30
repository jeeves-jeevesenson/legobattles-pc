// Linux desktop only. Start before the interactive loop, finish after the
// compositor joins. The SDL and composite threads never share a sample slot.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <unistd.h>

namespace lb_trace {
using Clock = std::chrono::steady_clock;
using Micros = std::chrono::microseconds;

struct Sample {
    int64_t time_us;
    const char* event; // string literal, never user data
    int64_t a, b, c;
};

class Recorder {
    std::unique_ptr<Sample[]> samples;
    std::atomic<uint64_t> count{0};
    Clock::time_point epoch{};
    size_t capacity = 0;

  public:
    void start(size_t limit = 262144) {
        const char* flag = std::getenv("LB_FRAME_TRACE");
        if (!flag || flag[0] != '1' || flag[1]) return;
        samples.reset(new (std::nothrow) Sample[limit]);
        if (!samples) {
            std::fputs("[trace] unable to allocate timing buffer\n", stderr);
            return;
        }
        capacity = limit;
        count.store(0, std::memory_order_relaxed);
        epoch = Clock::now();
    }

    bool enabled() const { return bool(samples); }

    void record(const char* event, int64_t a = 0, int64_t b = 0, int64_t c = 0) {
        if (!enabled()) return;
        const auto index = count.fetch_add(1, std::memory_order_relaxed);
        if (index >= capacity) return;
        samples[index] = {std::chrono::duration_cast<Micros>(Clock::now() - epoch).count(),
                          event, a, b, c};
    }

    // Called only once all writers have returned. Never delay a save flush.
    void finish() {
        if (!enabled()) return;
        auto data = std::move(samples);
        char path[] = "lb-frames-XXXXXX.csv";
        const int fd = mkstemps(path, 4);
        FILE* out = fd < 0 ? nullptr : fdopen(fd, "w");
        if (!out) {
            if (fd >= 0) {
                close(fd);
                std::remove(path);
            }
            std::perror("[trace] open");
            return;
        }
        const uint64_t total = count.load(std::memory_order_relaxed);
        const uint64_t used = total < capacity ? total : capacity;
        std::fprintf(out, "time_us,event,a,b,c\n");
        for (uint64_t i = 0; i < used; ++i) {
            const Sample& s = data[i];
            std::fprintf(out, "%lld,%s,%lld,%lld,%lld\n", (long long)s.time_us, s.event,
                         (long long)s.a, (long long)s.b, (long long)s.c);
        }
        std::fprintf(out, "%lld,end,%llu,%llu,0\n",
                     (long long)std::chrono::duration_cast<Micros>(Clock::now() - epoch).count(),
                     (unsigned long long)used, (unsigned long long)(total - used));
        const bool failed = std::ferror(out);
        if (std::fclose(out) || failed) {
            std::fprintf(stderr, "[trace] incomplete file %s\n", path);
            return;
        }
        std::fprintf(stderr, "[trace] %s: %llu samples, %llu dropped\n", path,
                     (unsigned long long)used, (unsigned long long)(total - used));
    }
};

inline Recorder frames;

// The second window can block the main render thread independently of the
// main swap. Measure wall time inside SDL, never call this scanout latency.
template <typename Present>
inline void present(const char* event, Present submit) {
    if (!frames.enabled()) {
        submit();
        return;
    }
    const auto before = Clock::now();
    submit();
    frames.record(event, std::chrono::duration_cast<Micros>(Clock::now() - before).count());
}
} // namespace lb_trace
