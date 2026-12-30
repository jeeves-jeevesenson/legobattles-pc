#include "lb_smooth.inc"

#include <cstdio>
#include <cstring>
#include <string>

static int failures = 0;

static void check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

static std::string format_line(SmoothMeter& meter, std::uint32_t audio_rate,
                               std::uint64_t frequency) {
    char buf[160]{};
    const int n = meter.line(buf, sizeof(buf), audio_rate, frequency);
    check(n > 0 && static_cast<std::size_t>(n) == std::strlen(buf),
          "line returns formatted length");
    return std::string(buf);
}

int main() {
    constexpr std::uint32_t kRate = 48000;
    constexpr std::uint64_t kFreq = 1000000;

    {
        SmoothMeter m;
        m.callback(0, 512, true);
        m.callback(0, 512, true);
        const std::string out = format_line(m, kRate, kFreq);
        check(out.find("audio gaps 0, longest 0 ms") != std::string::npos,
              "no gap reports 0 gaps and 0 ms");
    }

    {
        SmoothMeter m;
        m.callback(480, 512, true);
        m.callback(0, 512, true);
        m.callback(1440, 2048, true);
        m.callback(0, 512, true);
        const std::string out = format_line(m, kRate, kFreq);
        check(out.find("audio gaps 2, longest 30 ms") != std::string::npos,
              "two gaps report count 2 and longer duration");
    }

    {
        SmoothMeter m;
        m.callback(240, 512, true);
        m.callback(480, 512, true);
        m.callback(720, 1024, true);
        m.callback(0, 512, true);
        const std::string out = format_line(m, kRate, kFreq);
        check(out.find("audio gaps 1, longest 30 ms") != std::string::npos,
              "three consecutive short callbacks count as one summed gap");
    }

    {
        SmoothMeter m;
        m.callback(512, 512, false);
        m.callback(512, 512, false);
        const std::string before = format_line(m, kRate, kFreq);
        check(before.find("audio gaps 0, longest 0 ms") != std::string::npos,
              "nothing counts before audio has started");

        m.callback(480, 512, true);
        m.callback(960, 1024, false);
        m.callback(480, 512, true);
        const std::string after = format_line(m, kRate, kFreq);
        check(after.find("audio gaps 2, longest 10 ms") != std::string::npos,
              "not started ends an open gap without counting");
    }

    {
        SmoothMeter m;
        m.callback(480, 512, true);
        m.callback(0, 512, true);
        m.picture(100000, kFreq);
        m.picture(140000, kFreq);
        (void)format_line(m, kRate, kFreq);

        const std::string next = format_line(m, kRate, kFreq);
        check(next == "[lb_smooth] audio gaps 0, longest 0 ms; pictures 0, late 0, longest 0 ms\n",
              "next period starts at zero");

        SmoothMeter across;
        across.callback(480, 512, true);
        const std::string p1 = format_line(across, kRate, kFreq);
        check(p1.find("audio gaps 1, longest 10 ms") != std::string::npos,
              "open gap counts in period where it began");
        across.callback(960, 1024, true);
        const std::string p2 = format_line(across, kRate, kFreq);
        check(p2.find("audio gaps 0, longest 30 ms") != std::string::npos,
              "open gap continuation does not recount and updates next period longest");
    }

    {
        SmoothMeter m;
        m.picture(0, kFreq);
        m.picture(16700, kFreq);
        m.picture(33400, kFreq);
        m.picture(50100, kFreq);
        const std::string out = format_line(m, kRate, kFreq);
        check(out.find("pictures 3, late 0, longest 17 ms") != std::string::npos,
              "even 16.7 ms pictures are not late and round to 17 ms");
    }

    {
        SmoothMeter m;
        m.picture(0, kFreq);
        m.picture(16700, kFreq);
        m.picture(41700, kFreq);
        m.picture(81700, kFreq);
        m.picture(98400, kFreq);
        const std::string out = format_line(m, kRate, kFreq);
        check(out.find("pictures 4, late 1, longest 40 ms") != std::string::npos,
              "one 40 ms interval gives late 1 and longest 40 ms");
    }

    {
        SmoothMeter m;
        m.picture(1000000000ULL, kFreq);
        const std::string first = format_line(m, kRate, kFreq);
        check(first.find("pictures 0, late 0, longest 0 ms") != std::string::npos,
              "first picture records no interval");

        m.picture(1000040000ULL, kFreq);
        const std::string second = format_line(m, kRate, kFreq);
        check(second.find("pictures 1, late 1, longest 40 ms") != std::string::npos,
              "line preserves last picture timestamp across periods");
    }

    {
        SmoothMeter m;
        m.callback(512, 512, true);
        m.callback(0, 512, true);
        m.callback(256, 512, true);
        m.callback(0, 512, true);
        m.picture(1000, kFreq);
        m.picture(17700, kFreq);
        m.picture(57700, kFreq);
        m.picture(74400, kFreq);
        const std::string exact = format_line(m, 32768, kFreq);
        check(exact ==
                  "[lb_smooth] audio gaps 2, longest 16 ms; pictures 3, late 1, longest 40 ms\n",
              "exact formatted line matches specification");

        m.callback(512, 512, true);
        m.picture(114400, 0);
        const std::string zero_rates = format_line(m, 0, 0);
        check(zero_rates ==
                  "[lb_smooth] audio gaps 1, longest 0 ms; pictures 1, late 0, longest 0 ms\n",
              "zero audio rate and frequency report 0 ms");
    }

    {
        SmoothMeter m;
        const std::uint64_t t0 = 5000000;
        check(!m.due(t0, kFreq), "due() false on first call");
        check(!m.due(t0 + 29900000, kFreq), "due() false at 29.9 seconds");
        check(m.due(t0 + 30000000, kFreq), "due() true at 30.0 seconds");
        check(!m.due(t0 + 30000000, kFreq), "due() false right after firing");
        check(!m.due(t0 + 59900000, kFreq), "due() false at 29.9 seconds into next period");
        check(m.due(t0 + 60000000, kFreq), "due() true at 30.0 seconds into next period");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
