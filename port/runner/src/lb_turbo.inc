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
