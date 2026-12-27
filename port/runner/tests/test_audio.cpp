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
int main() {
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
}
