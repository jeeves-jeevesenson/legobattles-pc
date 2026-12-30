"""Buffer cutscene audio and keep manual fast-forward separate from intro skipping."""

from pathlib import Path

from anchors import Source


def apply(tree: Path) -> None:
    source = Source(tree / "runner/src/frontend.cpp")
    source.replace(
        r"""        if (audio_pace_floor > kAudioQueueFrames + kGlideStepFrames)
            audio_pace_floor -= kGlideStepFrames;
        else
            audio_pace_floor = kAudioQueueFrames;
""",
        r"""        // One additional movie frame of sound for the decoder's bursts. Gameplay stays at the original floor.
        const uint32_t lb_floor = lb_visuals_theatre_active() ? kAudioQueueFrames + 2048u : kAudioQueueFrames;
        if (audio_pace_floor > lb_floor + kGlideStepFrames)
            audio_pace_floor -= kGlideStepFrames;
        else
            audio_pace_floor = lb_floor;
""",
    )
    source.replace(
        '#include "frontend.h"\n',
        r"""#include "frontend.h"
#include <SoundTouch.h>
#include "lb_smooth.inc"
static SmoothMeter lb_smooth;
extern "C" int lb_display_change_waits(void);
extern "C" void lb_display_change_ready(void);
""",
    )
    source.replace(
        '    std::atomic<uint64_t> underruns{0};\n',
        r"""    const bool measure = std::getenv("LB_FF_AUDIO_LOG") != nullptr;
    std::atomic<uint64_t> audible{0}, callbacks{0};
    std::atomic<uint64_t> underruns{0};
""",
    )
    source.replace(
        '    if (take < requested && queue->started.load(std::memory_order_relaxed))\n',
        r"""    if (queue->measure) {
        queue->callbacks.fetch_add(1,std::memory_order_relaxed);
        for (unsigned j=0;j<2*take;j++) if (std::abs(int(output[j]))>10) {
            queue->audible.fetch_add(1,std::memory_order_relaxed); break;
        }
    }
    lb_smooth.callback(requested - take, requested, queue->started.load(std::memory_order_relaxed));
    if (take < requested && queue->started.load(std::memory_order_relaxed))
""",
    )
    source.replace(
        'uint32_t drain_audio(SDL_AudioDeviceID device, AudioQueue& queue,\n'
        '                     bool throttle, uint32_t pace_floor, bool& queue_error) {\n'
        '    if (!device) return 0;\n'
        '    std::array<int16_t, 2048> samples{};\n',
        'void discard_spu_output();\n'
        '#include "lb_turbo.inc"\n'
        '\n'
        'uint32_t drain_audio(SDL_AudioDeviceID device, AudioQueue& queue,\n'
        '                     bool throttle, uint32_t pace_floor, bool& queue_error, int& fade) {\n'
        '    if (!device) return 0;\n'
        '    std::array<int16_t, kAudioRecoveryMaxScratchFrames * 2u> samples{};\n',
    )
    source.replace(
        '        const uint32_t frames = nds_spu_read_output(samples.data(), 1024);\n'
        '        if (!frames) break;\n',
        '        uint32_t frames = nds_spu_read_output(samples.data(), 1024);\n'
        '        if (!frames) break;\n'
        '        if (throttle && !fade && lb_audio_recovery_enabled()) {\n'
        '            const uint32_t queued_now = audio_queue_count(device, queue);\n'
        '            if (queued_now < kAudioRecoveryThresholdFrames)\n'
        '                frames = lb_audio_recover_block(\n'
        '                    samples.data(), frames, kAudioRecoveryMaxScratchFrames,\n'
        '                    queued_now);\n'
        '        }\n',
    )
    source.replace(
        '            if (kAudioCapacityFrames - queue.count >= frames) {\n',
        r"""            if (fade) {
                const unsigned overlap = std::min({frames,queue.count,(unsigned)fade});
                queue.write = (queue.write+kAudioCapacityFrames-overlap)%kAudioCapacityFrames;
                queue.count -= overlap;
                for (unsigned i=0;i<overlap;i++) for(unsigned c=0;c<2;c++) {
                    const int old = queue.samples[2*((queue.write+i)%kAudioCapacityFrames)+c];
                    const int j = 2*i+c;
                    samples[j] = (old*int(overlap-i)+samples[j]*int(i+1))/int(overlap+1);
                }
                fade = 0;
            }
            if (kAudioCapacityFrames - queue.count >= frames) {
""",
    )
    source.replace(
        '    bool turbo_pressed = false;\n',
        r"""    TurboAudio ff_audio;
    bool intro_skip = false;
    bool turbo_pressed = false;
""",
    )
    source.replace(
        r"""        const bool lb_turbo_want =
            turbo_pressed || lb_boot_skip_wanted();  /* SG-0016 */
        if (lb_turbo_want != turbo_active) {
            turbo_active = lb_turbo_want;
""",
        r"""        const bool skip_now = lb_boot_skip_wanted();
        const bool manual_before = turbo_active && !intro_skip;
        turbo_active = turbo_pressed || skip_now;
        if (skip_now != intro_skip) {
            intro_skip = skip_now;
""",
    )
    source.replace(
        r"""            std::fprintf(stderr, "[sdl] turbo %s\n",
                         turbo_active ? "on" : "off");
""",
        r"""        }
        const bool manual_ff = turbo_active && !intro_skip;
        if (manual_before != manual_ff) {
            if (manual_ff) {
                ff_audio.begin(audio_queue);
                audio_start_threshold = kAudioQueueFrames;
            } else ff_audio.finish(audio, audio_queue);
            std::fprintf(stderr,"[sdl] turbo %s\n",manual_ff ? "on" : "off");
""",
    )
    source.replace(
        r"""        if (turbo_active) {
            discard_spu_output();
""",
        r"""        if (intro_skip) {
            discard_spu_output();
        } else if (manual_ff) {
            queued = ff_audio.pump(audio,audio_queue);
""",
    )
    source.replace(
        '                audio_queue_error);\n',
        '                audio_queue_error, ff_audio.fade);\n',
    )
    source.replace(
        '        if (audio && !audio_started && !turbo_active &&\n',
        '        if (audio && !audio_started && !intro_skip &&\n',
    )
    source.replace(
        '            lb_last_present = lb_now;\n',
        r"""            lb_last_present = lb_now;
            lb_smooth.picture(lb_now, frequency);
            if (lb_smooth.due(lb_now, frequency)) {
                char lb_line[160];
                if (lb_smooth.line(lb_line, sizeof(lb_line), kAudioFrequency, frequency) > 0) std::fputs(lb_line, stderr);
            }
""",
    )
    source.replace(
        'constexpr uint32_t kAudioCapacityFrames = 65536;\n',
        'constexpr uint32_t kAudioCapacityFrames = 65536;\n'
        '// A display change holds up the loop. This much sound is ready before (275 ms).\n'
        'constexpr uint32_t kDisplayChangeFrames = 9000;\n',
    )
    source.replace(
        '            audio_pace_floor = lb_floor;\n'
        '        uint32_t queued = audio_queue_count(audio, audio_queue);\n',
        '            audio_pace_floor = lb_floor;\n'
        '        uint32_t queued = audio_queue_count(audio, audio_queue);\n'
        '        if (lb_display_change_waits()) {\n'
        '            // Run ahead until enough sound is waiting, then let the display change.\n'
        '            if (audio && audio_started && !turbo_active && queued < kDisplayChangeFrames)\n'
        '                audio_pace_floor = kDisplayChangeFrames;\n'
        '            else\n'
        '                lb_display_change_ready();\n'
        '        }\n',
    )
    source.write()
