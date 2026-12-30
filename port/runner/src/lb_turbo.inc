// Normal-speed audio underrun recovery: extend one raw stereo block in place
// with a single waveform-matched backwards jump when the SDL queue runs low.
// The device takes 1024 frames at a time, and in a battle of a hundred units a
// game step lasts up to 85 ms. So the stretching starts while more than two reads
// are left, not only when the queue is nearly empty. In calm play it was never
// below 3055.
constexpr uint32_t kAudioRecoveryThresholdFrames = 2800u;
constexpr uint32_t kAudioRecoverySevereFrames = 2000u;
constexpr uint32_t kAudioRecoveryXfadeFrames = 96u;  // ~2.9 ms at 32728 Hz
constexpr uint32_t kAudioRecoveryMinFrames = 256u;
constexpr uint32_t kAudioRecoverySearchRadius = 50u;
constexpr uint32_t kAudioRecoveryMaxScratchFrames = 2048u;

inline bool lb_audio_recovery_enabled() {
    const char* env = std::getenv("LB_AUDIO_RECOVERY");
    return !(env && env[0] == '0' && env[1] == '\0');
}

inline uint32_t lb_audio_recover_block(int16_t* samples, uint32_t frames,
                                       uint32_t max_frames,
                                       uint32_t queued_frames) {
    if (!samples || queued_frames >= kAudioRecoveryThresholdFrames ||
        frames < kAudioRecoveryMinFrames || max_frames <= frames)
        return frames;

    // Ramp target extension from 5% near the threshold up to 55% in severe
    // deficit, peaking around ~60% after lag search.
    uint32_t target_permille = 550u;
    if (queued_frames > kAudioRecoverySevereFrames) {
        const uint32_t above = queued_frames - kAudioRecoverySevereFrames;
        const uint32_t span =
            kAudioRecoveryThresholdFrames - kAudioRecoverySevereFrames;
        target_permille = 550u - (500u * above) / span;
    }

    const uint32_t xfade = kAudioRecoveryXfadeFrames;
    const uint32_t hard_max_lag = std::min(max_frames - frames, frames - xfade);
    if (hard_max_lag == 0u)
        return frames;

    const uint32_t target = std::clamp(
        static_cast<uint32_t>((uint64_t(frames) * target_permille) / 1000u),
        1u, hard_max_lag);
    const uint32_t lag_min =
        (target > kAudioRecoverySearchRadius + 1u)
            ? (target - kAudioRecoverySearchRadius)
            : 1u;
    const uint32_t lag_max =
        std::min(hard_max_lag, target + kAudioRecoverySearchRadius);

    // Compare candidate past windows against the outgoing window at
    // a = frames - xfade in both stereo channels using overflow-safe 64-bit math.
    const uint32_t a = frames - xfade;
    uint32_t best_lag = target;
    uint64_t best_err = 0u;
    uint32_t best_dist = 0u;
    bool have_best = false;

    for (uint32_t lag = lag_min; lag <= lag_max; ++lag) {
        const uint32_t b = a - lag;
        uint64_t err = 0u;
        for (uint32_t k = 0u; k < xfade; ++k) {
            const uint32_t ia = 2u * (a + k);
            const uint32_t ib = 2u * (b + k);
            const int64_t dl = int64_t(samples[ia]) - int64_t(samples[ib]);
            const int64_t dr =
                int64_t(samples[ia + 1u]) - int64_t(samples[ib + 1u]);
            err += uint64_t(dl * dl) + uint64_t(dr * dr);
        }
        const uint32_t dist = (lag >= target) ? (lag - target) : (target - lag);
        if (!have_best || err < best_err ||
            (err == best_err && dist < best_dist)) {
            have_best = true;
            best_err = err;
            best_dist = dist;
            best_lag = lag;
        }
    }

    const uint32_t b = a - best_lag;
    std::array<int16_t, kAudioRecoveryXfadeFrames * 2u> xfade_buf{};
    const int64_t denom = int64_t(xfade + 1u);
    for (uint32_t k = 0u; k < xfade; ++k) {
        const int64_t w_out = int64_t(xfade - k);
        const int64_t w_in = int64_t(k + 1u);
        const uint32_t ia = 2u * (a + k);
        const uint32_t ib = 2u * (b + k);
        for (uint32_t c = 0u; c < 2u; ++c) {
            const int64_t mixed =
                (int64_t(samples[ia + c]) * w_out +
                 int64_t(samples[ib + c]) * w_in) /
                denom;
            xfade_buf[2u * k + c] =
                static_cast<int16_t>(std::clamp<int64_t>(mixed, -32768, 32767));
        }
    }

    // Shift suffix [b + xfade, frames) right by best_lag in reverse, then
    // write the crossfade window. First and last frames remain untouched.
    for (uint32_t j = frames; j-- > b + xfade;) {
        samples[2u * (j + best_lag)] = samples[2u * j];
        samples[2u * (j + best_lag) + 1u] = samples[2u * j + 1u];
    }
    for (uint32_t k = 0u; k < xfade; ++k) {
        samples[2u * (a + k)] = xfade_buf[2u * k];
        samples[2u * (a + k) + 1u] = xfade_buf[2u * k + 1u];
    }
    return frames + best_lag;
}

// Keep manual fast-forward audible. Only the game thread runs SoundTouch.
// Measure SPU production instead of assuming the speed slider is reached.
struct TurboAudio {
    soundtouch::SoundTouch stretch;
    uint64_t then = 0;
    double speed = 1.0;
    double frames = 0;
    int fade = 0;
    bool diagnostic = std::getenv("LB_FF_AUDIO_LOG") != nullptr;
    uint64_t starved = 0, produced = 0, heard = 0, calls = 0;
    TurboAudio() {
        stretch.setSampleRate(kAudioFrequency);
        stretch.setChannels(2);
        stretch.setSetting(SETTING_USE_QUICKSEEK, 1);
        stretch.setSetting(SETTING_SEQUENCE_MS, 25);
        stretch.setSetting(SETTING_SEEKWINDOW_MS, 10);
        stretch.setSetting(SETTING_OVERLAP_MS, 6);
    }

    // Overlap the next block with 3 ms of queued audio on release.
    void finish(SDL_AudioDeviceID device, AudioQueue& q) {
        if (diagnostic)
            std::fprintf(stderr, "[ff_audio] speed=%.2f out=%llu gaps=%llu\n", speed,
                         (unsigned long long)produced,
                         (unsigned long long)(q.underruns.load() - starved));
        if (diagnostic)
            std::fprintf(stderr, "[ff_audio] audible=%llu/%llu queued=%u ticks=%llu\n",
                         (unsigned long long)(q.audible.load() - heard),
                         (unsigned long long)(q.callbacks.load() - calls),
                         audio_queue_count(device, q), (unsigned long long)SDL_GetTicks64());
        stretch.clear();
        if (!device || !produced)
            return;
        SDL_LockAudioDevice(device);
        fade = std::min(q.count, 96u);
        SDL_UnlockAudioDevice(device);
    }
    void begin(AudioQueue& q) {
        then = SDL_GetPerformanceCounter();
        speed = 1.0;
        frames = 0;
        produced = 0;
        calls = q.callbacks.load();
        heard = q.audible.load();
        starved = q.underruns.load();
    }
    uint32_t pump(SDL_AudioDeviceID device, AudioQueue& q) {
        if (!device) {
            discard_spu_output();
            return 0;
        }
        std::array<int16_t, 2048> raw;
        std::array<float, 2048> buf;
        const uint64_t now = SDL_GetPerformanceCounter();
        const double dt = double(now - then) / SDL_GetPerformanceFrequency();
        uint32_t count = audio_queue_count(device, q);
        bool first = true;
        while (const uint32_t n = nds_spu_read_output(raw.data(), 1024)) {
            frames += n;
            if (first) {
                first = false;
                // Hold about three callback periods in reserve. Never wait
                // for playback or allow a long tail of sounds after Tab.
                double feedback = std::clamp((double(count) - 2600.0) / 4500.0, -0.45, 0.75);
                stretch.setTempo(std::clamp(speed * (1.0 + feedback), 0.55, 20.0));
            }
            for (unsigned i = 0; i < 2 * n; i++)
                buf[i] = raw[i] / 32768.f;
            stretch.putSamples(buf.data(), n);
            while (const unsigned got = stretch.receiveSamples(buf.data(), 1024)) {
                for (unsigned i = 0; i < 2 * got; i++)
                    raw[i] = int16_t(std::clamp(buf[i] * 32768.f, -32768.f, 32767.f));
                SDL_LockAudioDevice(device);
                const unsigned take = std::min(got, 5120u - std::min(q.count, 5120u));
                for (unsigned i = 0; i < take; i++) {
                    q.samples[2 * q.write] = raw[2 * i];
                    q.samples[2 * q.write + 1] = raw[2 * i + 1];
                    q.write = (q.write + 1) % kAudioCapacityFrames;
                }
                q.count += take;
                produced += take;
                count = q.count;
                SDL_UnlockAudioDevice(device);
            }
        }
        // One pump may contain several SPU reads at the same timestamp.
        // Close the measurement window only after the entire burst drains.
        // The next pump uses the new estimate for all its chunks.
        if (!first && dt >= 0.030) {
            const double actual = frames / (dt * kAudioFrequency);
            speed = std::clamp(0.3 * speed + 0.7 * actual, 0.65, 16.0);
            frames = 0;
            then = now;
        }
        return count;
    }
};
