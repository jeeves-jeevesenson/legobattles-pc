// Feed a synthetic stereo tone into the real fast-forward path. Count zero
// crossings after startup to check pitch and let a fake audio device drain
// the queue in callback-sized blocks.
#include <SoundTouch.h>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <atomic>
#include <vector>
using SDL_AudioDeviceID = int;
constexpr int kAudioFrequency = 33513982 / 1024;
constexpr unsigned kAudioCapacityFrames = 65536;
struct AudioQueue {
    std::array<int16_t, kAudioCapacityFrames * 2> samples{};
    unsigned count = 3072, read = 0, write = 3072;
    std::atomic<uint64_t> callbacks{0}, underruns{0}, audible{0};
};
void SDL_LockAudioDevice(int) {}
void SDL_UnlockAudioDevice(int) {}
void discard_spu_output() {}
unsigned audio_queue_count(int, AudioQueue& q) { return q.count; }
uint64_t tick = 0, pos = 0;
uint64_t SDL_GetPerformanceCounter() { return tick; }
uint64_t SDL_GetTicks64() { return tick * 1000 / kAudioFrequency; }
uint64_t SDL_GetPerformanceFrequency() { return kAudioFrequency; }
unsigned pending = 0;
unsigned nds_spu_read_output(int16_t* frame, unsigned n) {
    n = std::min(n, pending);
    for (unsigned i = 0; i < n; i++)
        frame[2 * i] = frame[2 * i + 1] =
            int16_t(12000 * sin(2 * M_PI * 440 * pos++ / kAudioFrequency));
    pending -= n;
    return n;
}
#include "lb_turbo.inc"
// A single pump can drain several chunks. Include every chunk from the
// window that just ended, even when its last block is short.
static bool burst_window() {
    AudioQueue q;
    TurboAudio audio;
    tick = 0;
    audio.begin(q);
    tick = 1094;
    pending = 2188;
    audio.pump(1, q);
    const bool ok = std::abs(audio.speed - 1.7) < 1e-6 && audio.frames == 0;
    std::printf("Burst tempo=%.3f, carried frames=%.0f\n", audio.speed, audio.frames);
    // Next interval spans two calls, with the first below the 30 ms
    // measurement boundary. No samples should leak across either boundary.
    tick += 547;
    pending = 1094;
    audio.pump(1, q);
    if (audio.frames != 1094) return false;
    tick += 547;
    pending = 1094;
    audio.pump(1, q);
    if (audio.frames != 0 || std::abs(audio.speed - 1.91) > 1e-6) return false;
    audio.finish(1, q);
    audio.begin(q);
    return ok && audio.frames == 0 && audio.speed == 1.0;
}

struct SlowdownResult {
    uint64_t underruns = 0;
    unsigned max_queue = 0;
    unsigned steady_max_queue = 0;
    double freq = 0.0;
};

static SlowdownResult run_slowdown(double rate, bool enabled) {
    AudioQueue q;
    pos = 0;
    for (unsigned i = 0; i < q.count; ++i) {
        const int16_t s =
            int16_t(12000 * std::sin(2 * M_PI * 440 * pos++ / kAudioFrequency));
        q.samples[2u * i] = s;
        q.samples[2u * i + 1u] = s;
    }

    constexpr unsigned kTickFrames = 547u;
    const uint64_t total_frames = uint64_t(10) * kAudioFrequency;
    const uint64_t settle_frames = uint64_t(2) * kAudioFrequency;
    const int ticks = int(std::ceil(double(total_frames) * rate / kTickFrames));

    SlowdownResult res;
    res.max_queue = q.count;
    uint64_t next = 1024u;
    unsigned n = 0, sign = 0, edges = 0;
    std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> buf{};

    for (int i = 1; i <= ticks; ++i) {
        const uint64_t now =
            uint64_t(std::llround(i * double(kTickFrames) / rate));
        while (now >= next) {
            if (q.count < 1024u)
                q.underruns++;
            const unsigned used = std::min(q.count, 1024u);
            for (unsigned j = 0; j < used; ++j) {
                const int s = q.samples[2u * q.read];
                q.read = (q.read + 1u) % kAudioCapacityFrames;
                if (next > settle_frames) {
                    ++n;
                    if (s > 0 && !sign)
                        ++edges;
                    sign = s > 0;
                }
            }
            q.count -= used;
            next += 1024u;
        }
        pending = kTickFrames;
        for (;;) {
            uint32_t frames = nds_spu_read_output(buf.data(), 1024u);
            if (!frames)
                break;
            if (enabled) {
                const uint32_t queued_now = audio_queue_count(1, q);
                if (queued_now < kAudioRecoveryThresholdFrames)
                    frames = lb_audio_recover_block(
                        buf.data(), frames, kAudioRecoveryMaxScratchFrames,
                        queued_now);
            }
            for (uint32_t j = 0; j < frames; ++j) {
                q.samples[2u * q.write] = buf[2u * j];
                q.samples[2u * q.write + 1u] = buf[2u * j + 1u];
                q.write = (q.write + 1u) % kAudioCapacityFrames;
            }
            q.count += frames;
            res.max_queue = std::max(res.max_queue, q.count);
            if (now > settle_frames)
                res.steady_max_queue = std::max(res.steady_max_queue, q.count);
        }
    }
    res.underruns = q.underruns.load();
    res.freq = n ? double(edges) * kAudioFrequency / n : 0.0;
    return res;
}

static bool slowdown_recovery() {
    for (double rate : {0.90, 0.70}) {
        const SlowdownResult off = run_slowdown(rate, false);
        const SlowdownResult on = run_slowdown(rate, true);
        std::printf(
            "Slowdown %.0f%% disabled_gaps=%llu enabled_gaps=%llu max_q=%u steady_q=%u freq=%.1f Hz\n",
            rate * 100.0, static_cast<unsigned long long>(off.underruns),
            static_cast<unsigned long long>(on.underruns), on.max_queue,
            on.steady_max_queue, on.freq);
        if (off.underruns == 0 || on.underruns != 0)
            return false;
        if (on.max_queue > 4300u || on.steady_max_queue > 4300u)   // 131 ms
            return false;
        if (std::fabs(on.freq - 440.0) > 8.0)
            return false;
    }
    return true;
}

// Game steps as they come: each one brings two pictures' worth of sound, the first
// after its heavy part and the second after the light one (measured with 50 units: 17
// to 22 ms and 4 to 5 ms of work, taken as three to one). The step times are those
// of the reference laptop with 100 units (median 44 ms, one in twenty 67 ms, the
// longest 85 ms) and with 50 (34, 45, 63). In calm play the pacing spreads them.
static bool battle_steps() {
    const struct { const char* name; std::vector<double> ms; double heavy; bool calm; uint64_t allowed; } fights[] = {
        {"100 units", {44, 43, 47, 41, 44, 58, 43, 40, 67, 44, 46, 42, 52, 44, 85, 43, 41, 45, 61, 44}, 0.75, false, 0},
        // Harder than the game: nothing until a step ends. The earlier limits: 111 gaps.
        {"100 units, all sound at the end of a step",
         {44, 43, 47, 41, 44, 58, 43, 40, 67, 44, 46, 42, 52, 44, 85, 43, 41, 45, 61, 44}, 1.0, false, 10},
        {"50 units", {34, 33, 35, 33, 34, 38, 33, 32, 45, 34, 33, 35, 33, 34, 63, 33, 32, 34, 41, 33}, 0.75, false, 0},
        {"no fight", {33.43, 36.43, 30.43, 33.43, 38.43, 28.43}, 0.5, true, 0},
    };
    bool good = true;
    for (const auto& fight : fights) {
        AudioQueue q;
        q.count = 3812u;   // so that calm play comes down to the 3055 seen in the game
        std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> buf{};
        double now = 0.0, next = 1024.0 * 1000.0 / kAudioFrequency;
        uint64_t gaps = 0, stretched = 0;
        unsigned least = q.count, most = 0;
        for (int step = 0; step < 600; ++step) {
            const double ms = fight.ms[size_t(step) % fight.ms.size()];
            for (double part : {fight.heavy, 1.0 - fight.heavy}) {
                now += ms * part;
                while (now >= next) {
                    gaps += q.count < 1024u;
                    q.count -= std::min(q.count, 1024u);
                    least = std::min(least, q.count);
                    next += 1024.0 * 1000.0 / kAudioFrequency;
                }
                const uint32_t frames = lb_audio_recover_block(
                    buf.data(), 547u, kAudioRecoveryMaxScratchFrames, q.count);
                stretched += frames - 547u;
                q.count += frames;
                if (step >= 100) most = std::max(most, q.count);
            }
        }
        std::printf("Game steps, %s: gaps=%llu queue %u to %u stretched=%.1f%%\n", fight.name,
                    static_cast<unsigned long long>(gaps), least, most, stretched / (600.0 * 1094.0) * 100.0);
        good = good && gaps <= fight.allowed && (!fight.calm || !stretched) && (fight.calm || most <= 4300u);
    }
    return good;
}

static bool recovery_edges() {
    // Exact healthy bypass at and above the threshold.
    {
        std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> buf{};
        for (uint32_t i = 0; i < 547u; ++i) {
            buf[2u * i] = int16_t((i * 131u) % 60000u - 30000);
            buf[2u * i + 1u] = int16_t((i * 257u) % 60000u - 30000);
        }
        const auto orig = buf;
        for (uint32_t q : {kAudioRecoveryThresholdFrames, 3072u}) {
            const uint32_t out = lb_audio_recover_block(
                buf.data(), 547u, kAudioRecoveryMaxScratchFrames, q);
            if (out != 547u || buf != orig)
                return false;
        }
    }

    // Tiny and short blocks must remain untouched even in severe deficit.
    for (uint32_t len : {0u, 1u, 2u, 32u, 96u, 128u, 255u}) {
        std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> buf{};
        buf.fill(12345);
        for (uint32_t i = 0; i < len; ++i) {
            buf[2u * i] = int16_t(-20000 + int(i) * 50);
            buf[2u * i + 1u] = int16_t(20000 - int(i) * 50);
        }
        const auto orig = buf;
        const uint32_t out = lb_audio_recover_block(
            buf.data(), len, kAudioRecoveryMaxScratchFrames, 0u);
        if (out != len || buf != orig)
            return false;
    }

    // Maximum 1024-frame block: bounded expansion, exact endpoints, and
    // stereo quadrature phase preservation across the splice.
    {
        constexpr double kAmp = 20000.0;
        std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> buf{};
        for (uint32_t i = 0; i < 1024u; ++i) {
            const double ph = 2.0 * M_PI * 440.0 * i / kAudioFrequency;
            buf[2u * i] = int16_t(std::llround(kAmp * std::sin(ph)));
            buf[2u * i + 1u] = int16_t(std::llround(kAmp * std::cos(ph)));
        }
        const int16_t first_l = buf[0], first_r = buf[1];
        const int16_t last_l = buf[2u * 1023u], last_r = buf[2u * 1023u + 1u];
        const uint32_t out = lb_audio_recover_block(
            buf.data(), 1024u, kAudioRecoveryMaxScratchFrames, 0u);
        if (out <= 1024u || out > 1650u)
            return false;
        if (buf[0] != first_l || buf[1] != first_r ||
            buf[2u * (out - 1u)] != last_l ||
            buf[2u * (out - 1u) + 1u] != last_r)
            return false;
        for (uint32_t i = 0; i < out; ++i) {
            const double l = buf[2u * i];
            const double r = buf[2u * i + 1u];
            const double energy = l * l + r * r;
            if (energy < 0.90 * kAmp * kAmp || energy > 1.10 * kAmp * kAmp)
                return false;
        }
    }

    // Full-scale stereo extremes: alternating INT16_MIN/INT16_MAX, constant
    // extremes, and right-only tone (verifying both channels in LSE).
    {
        std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> buf{};
        for (uint32_t i = 0; i < 547u; ++i) {
            buf[2u * i] = (i & 1u) ? int16_t(32767) : int16_t(-32768);
            buf[2u * i + 1u] = (i & 1u) ? int16_t(-32768) : int16_t(32767);
        }
        const int16_t fl = buf[0], fr = buf[1];
        const int16_t ll = buf[2u * 546u], lr = buf[2u * 546u + 1u];
        const uint32_t out = lb_audio_recover_block(
            buf.data(), 547u, kAudioRecoveryMaxScratchFrames, 0u);
        if (out <= 547u || out > kAudioRecoveryMaxScratchFrames)
            return false;
        if (buf[0] != fl || buf[1] != fr ||
            buf[2u * (out - 1u)] != ll || buf[2u * (out - 1u) + 1u] != lr)
            return false;

        for (uint32_t i = 0; i < 547u; ++i) {
            buf[2u * i] = int16_t(-32768);
            buf[2u * i + 1u] = int16_t(32767);
        }
        const uint32_t dc_out = lb_audio_recover_block(
            buf.data(), 547u, kAudioRecoveryMaxScratchFrames, 0u);
        if (dc_out <= 547u)
            return false;
        for (uint32_t i = 0; i < dc_out; ++i) {
            if (buf[2u * i] != int16_t(-32768) ||
                buf[2u * i + 1u] != int16_t(32767))
                return false;
        }

        buf.fill(0);
        for (uint32_t i = 0; i < 547u; ++i) {
            const double ph = 2.0 * M_PI * 440.0 * i / kAudioFrequency;
            buf[2u * i] = 0;
            buf[2u * i + 1u] = int16_t(std::llround(32767.0 * std::sin(ph)));
        }
        const uint32_t r_out = lb_audio_recover_block(
            buf.data(), 547u, kAudioRecoveryMaxScratchFrames, 0u);
        if (r_out <= 547u)
            return false;
        const double expected_lag = 4.0 * double(kAudioFrequency) / 440.0;
        if (std::fabs(double(r_out - 547u) - expected_lag) > 2.0)
            return false;
        for (uint32_t i = 0; i < r_out; ++i) {
            if (buf[2u * i] != 0)
                return false;
        }
    }

    // Tight max_frames cap and mild-vs-severe deficit scaling.
    {
        std::array<int16_t, 640u * 2u> buf{};
        buf.fill(777);
        const uint32_t capped =
            lb_audio_recover_block(buf.data(), 547u, 600u, 0u);
        if (capped <= 547u || capped > 600u)
            return false;
        if (buf[2u * 600u] != 777 || buf[2u * 600u + 1u] != 777)
            return false;

        std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> mild_buf{};
        std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> severe_buf{};
        const uint32_t mild = lb_audio_recover_block(
            mild_buf.data(), 547u, kAudioRecoveryMaxScratchFrames,
            kAudioRecoveryThresholdFrames - 100u);
        const uint32_t severe = lb_audio_recover_block(
            severe_buf.data(), 547u, kAudioRecoveryMaxScratchFrames, 0u);
        if (!(547u < mild && mild < severe && severe <= 547u + 350u))
            return false;
    }

#if defined(_POSIX_C_SOURCE) || defined(_GNU_SOURCE)
    unsetenv("LB_AUDIO_RECOVERY");
    if (!lb_audio_recovery_enabled())
        return false;
    setenv("LB_AUDIO_RECOVERY", "0", 1);
    if (lb_audio_recovery_enabled()) {
        unsetenv("LB_AUDIO_RECOVERY");
        return false;
    }
    unsetenv("LB_AUDIO_RECOVERY");
#endif
    return true;
}

int main() {
    if (!burst_window()) return 1;
    for (double speed : {1.3, 2., 4., 8.}) {
        AudioQueue q;
        TurboAudio audio;

        tick = 0;
        audio.begin(q);
        unsigned next = 1024, n = 0, sign = 0, edges = 0;
        for (int i = 1; i <= 480; i++) {
            tick = std::round(i * 2188.0 / speed);
            while (tick >= next) {
                if (q.count < 1024)
                    q.underruns++;
                unsigned used = std::min(q.count, 1024u);
                for (unsigned j = 0; j < used; j++) {
                    int s = q.samples[2 * q.read];
                    q.read = (q.read + 1) % kAudioCapacityFrames;
                    if (tick > kAudioFrequency) {
                        ++n;
                        if (s > 0 && !sign)
                            edges++;
                        sign = s > 0;
                    }
                }
                q.count -= used;
                next += 1024;
            }
            pending = 2188;
            audio.pump(1, q);
        }
        double freq = double(edges) * kAudioFrequency / n;
        printf("%.1fx frequency=%.1f Hz queue=%u underruns=%llu\n", speed, freq, q.count,
               static_cast<unsigned long long>(q.underruns.load()));
        if (!n || q.underruns || fabs(freq - 440) > 8)
            return 1;
    }
    if (!slowdown_recovery() || !battle_steps() || !recovery_edges())
        return 1;
    return 0;
}
