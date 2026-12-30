#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <vector>

#include "lb_steps.inc"

namespace {

constexpr uint64_t kPeriod = 16715;
constexpr uint64_t kStepPeriod = kPeriod * 2u;
constexpr uint64_t kMaxLead = 12000;
constexpr uint64_t kLeadDecay = 50;
constexpr uint64_t kMinGap = kPeriod * 8u / 5u;

struct OldPacer {
    int late_run = 0;

    uint64_t wait_to(uint64_t now, uint64_t& deadline, uint64_t target,
                     uint64_t period, bool pair, bool /*field*/, bool brief) {
        const bool late = deadline != 0 && now > target;
        const bool keep = late && pair && late_run == 0 &&
            now - deadline < period;
        late_run = late ? late_run + 1 : 0;
        uint64_t due = target;
        if (deadline == 0 || (late && !keep) || brief) {
            deadline = now;
            due = now;
        }
        return due;
    }
};

struct Lcg {
    uint64_t state;

    explicit Lcg(uint64_t seed) : state(seed) {}

    uint32_t next_u32() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 32);
    }

    int64_t spread(uint64_t range) {
        if (range == 0)
            return 0;
        const uint64_t span = range * 2u + 1u;
        return static_cast<int64_t>(next_u32() % span) - static_cast<int64_t>(range);
    }
};

struct StepWork {
    uint64_t heavy;
    uint64_t light;
};

uint64_t sample_work(uint64_t base, uint64_t range, Lcg& rng) {
    const int64_t total = static_cast<int64_t>(base) + rng.spread(range);
    return total > 0 ? static_cast<uint64_t>(total) : 0u;
}

std::vector<StepWork> make_series(std::size_t count, uint64_t heavy, uint64_t heavy_spread,
                                  uint64_t light, uint64_t light_spread, uint64_t seed) {
    Lcg rng(seed);
    std::vector<StepWork> series;
    series.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        series.push_back(StepWork{
            sample_work(heavy, heavy_spread, rng),
            sample_work(light, light_spread, rng),
        });
    }
    return series;
}

template <typename Pacer>
std::vector<uint64_t> run_steps(const std::vector<StepWork>& series) {
    Pacer pacer{};
    std::vector<uint64_t> pictures;
    pictures.reserve(series.size());

    uint64_t now = 0;
    uint64_t deadline = 0;
    uint64_t lead = 0;

    for (const StepWork& step : series) {
        now += step.heavy;
        if (deadline != 0 && now > deadline) {
            const uint64_t lag = now - deadline;
            if (lag > lead)
                lead = std::min(lag, kMaxLead);
        }
        const uint64_t field_target = deadline + lead;
        lead = lead > kLeadDecay ? lead - kLeadDecay : 0u;
        const uint64_t field_due =
            pacer.wait_to(now, deadline, field_target, kPeriod, true, true, false);
        if (now < field_due)
            now = field_due;
        pictures.push_back(now);
        deadline += kPeriod;

        now += step.light;
        const uint64_t light_due =
            pacer.wait_to(now, deadline, deadline, kPeriod, true, false, false);
        if (now < light_due)
            now = light_due;
        deadline += kPeriod;
    }
    return pictures;
}

uint64_t min_picture_gap(const std::vector<uint64_t>& pictures) {
    uint64_t best = ~uint64_t{0};
    for (std::size_t i = 1; i < pictures.size(); ++i) {
        const uint64_t gap = pictures[i] - pictures[i - 1];
        if (gap < best)
            best = gap;
    }
    return best;
}

double steps_per_second(const std::vector<uint64_t>& pictures) {
    const uint64_t elapsed = pictures.back() - pictures.front();
    return static_cast<double>(pictures.size() - 1) * 1000000.0 /
           static_cast<double>(elapsed);
}

uint64_t abs_diff(uint64_t a, uint64_t b) {
    return a > b ? a - b : b - a;
}

int g_passed = 0;
int g_failed = 0;

void check(bool ok, const char* msg) {
    if (ok) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "FAIL: %s\n", msg);
    }
}

}  // namespace

int main() {
    // 1. Light work: identical picture times to the earlier rule.
    {
        const auto series = make_series(500, 9000, 1000, 6700, 1000, 0x12345678ull);
        const auto next_pics = run_steps<StepPacer>(series);
        const auto prev_pics = run_steps<OldPacer>(series);
        check(next_pics == prev_pics,
              "light work: StepPacer matches earlier rule to the microsecond");
        check(min_picture_gap(next_pics) >= kMinGap,
              "light work: no two battle pictures closer than period * 8 / 5");
    }

    // 2. Regression check that fails without StepPacer: consecutive late halves
    // with pair=true keep the schedule in StepPacer, whereas OldPacer drops it.
    {
        StepPacer step{};
        OldPacer old{};
        uint64_t step_dl = 100000;
        uint64_t old_dl = 100000;

        const uint64_t now1 = step_dl + 5000;
        step.wait_to(now1, step_dl, step_dl, kPeriod, true, false, false);
        old.wait_to(now1, old_dl, old_dl, kPeriod, true, false, false);
        step_dl += kPeriod;
        old_dl += kPeriod;

        const uint64_t now2 = step_dl + 14000;
        step.wait_to(now2, step_dl, step_dl + kMaxLead, kPeriod, true, true, false);
        old.wait_to(now2, old_dl, old_dl + kMaxLead, kPeriod, true, true, false);

        check(step_dl == 100000 + kPeriod,
              "consecutive late halves: StepPacer keeps schedule within 2 periods");
        check(old_dl == now2,
              "consecutive late halves: earlier rule drops deadline to now");
    }

    // 3. Heavy battle: StepPacer sustains > 29.5 steps/s while earlier rule < 28.5.
    {
        const auto series = make_series(3000, 18500, 7000, 12000, 0, 0x9e3779b97f4a7c15ull);
        const auto next_pics = run_steps<StepPacer>(series);
        const auto prev_pics = run_steps<OldPacer>(series);
        const double next_rate = steps_per_second(next_pics);
        const double prev_rate = steps_per_second(prev_pics);
        if (!(next_rate > 29.5 && prev_rate < 28.5)) {
            std::fprintf(stderr, "  heavy rates: StepPacer=%.3f, OldPacer=%.3f\n",
                         next_rate, prev_rate);
        }
        check(next_rate > 29.5,
              "heavy battle: StepPacer gives more than 29.5 steps/s");
        check(prev_rate < 28.5,
              "heavy battle: earlier rule gives less than 28.5 steps/s");
        check(min_picture_gap(next_pics) >= kMinGap,
              "heavy battle: no two battle pictures closer than period * 8 / 5");
    }

    // 4. Overload: not fewer steps than the earlier rule, spacing preserved.
    {
        const auto series = make_series(3000, 26000, 5000, 16400, 5000, 0x517cc1b727220a95ull);
        const auto next_pics = run_steps<StepPacer>(series);
        const auto prev_pics = run_steps<OldPacer>(series);
        const double next_rate = steps_per_second(next_pics);
        const double prev_rate = steps_per_second(prev_pics);
        if (!(next_rate >= prev_rate && next_pics.back() <= prev_pics.back())) {
            std::fprintf(stderr, "  overload rates: StepPacer=%.3f, OldPacer=%.3f\n",
                         next_rate, prev_rate);
        }
        check(next_rate >= prev_rate && next_pics.back() <= prev_pics.back(),
              "overload: StepPacer does not produce fewer steps than earlier rule");
        check(min_picture_gap(next_pics) >= kMinGap,
              "overload: no two battle pictures closer than period * 8 / 5");
    }

    // 5. Single 120000 us hitch in light work: make up at most 2 periods and
    // settle back to 2 periods (within 100 us, ignoring lead decay) within 6 pictures.
    {
        auto series = make_series(320, 9000, 1000, 6700, 1000, 0x243f6a8885a308d3ull);
        constexpr std::size_t kHitch = 20;
        series[kHitch].heavy = 120000;
        const auto next_pics = run_steps<StepPacer>(series);
        const auto prev_pics = run_steps<OldPacer>(series);

        check(min_picture_gap(next_pics) >= kMinGap,
              "hitch: no two battle pictures closer than period * 8 / 5");

        uint64_t max_made_up = 0;
        for (std::size_t i = kHitch + 1; i < next_pics.size(); ++i) {
            const uint64_t expected = (i - kHitch) * kStepPeriod;
            const uint64_t actual = next_pics[i] - next_pics[kHitch];
            if (expected > actual) {
                const uint64_t made_up = expected - actual;
                if (made_up > max_made_up)
                    max_made_up = made_up;
            }
        }
        check(max_made_up > 0 && max_made_up <= kStepPeriod,
              "hitch: makes up lost time but at most 2 periods");
        check(prev_pics.back() - prev_pics[kHitch] >=
                  (prev_pics.size() - 1 - kHitch) * kStepPeriod,
              "hitch: earlier rule makes up zero time after hitch");

        std::size_t settled_at = 0;
        for (std::size_t d = 1; d <= 6; ++d) {
            const uint64_t gap = next_pics[kHitch + d] - next_pics[kHitch + d - 1];
            if (abs_diff(gap, kStepPeriod) <= 100) {
                settled_at = d;
                break;
            }
        }
        check(settled_at >= 1 && settled_at <= 6,
              "hitch: picture distance within 100 us of 2 periods within 6 pictures");

        bool stays_settled = true;
        for (std::size_t i = kHitch + 6; i < next_pics.size(); ++i) {
            const uint64_t gap = next_pics[i] - next_pics[i - 1];
            if (abs_diff(gap, kStepPeriod) > 100) {
                stays_settled = false;
                break;
            }
        }
        check(stays_settled,
              "hitch: picture distance remains within 100 us of 2 periods");
    }

    // 6a. pair=false: wait_to and deadline match earlier rule across random series.
    {
        Lcg rng(0xb7e151628aed2a6aull);
        StepPacer step{};
        OldPacer old{};
        uint64_t prime_dl = 50000;
        step.wait_to(50000, prime_dl, 50000, kPeriod, true, true, false);

        uint64_t now = 100000;
        uint64_t step_dl = 0;
        uint64_t old_dl = 0;
        bool ok = true;
        for (int i = 0; i < 500; ++i) {
            now += 2000u + (rng.next_u32() % 45000u);
            const bool field = (i & 1) == 0;
            const bool brief = (rng.next_u32() % 11u) == 0;
            if ((rng.next_u32() % 37u) == 0) {
                step_dl = 0;
                old_dl = 0;
            }
            const uint64_t lead = field ? (rng.next_u32() % (kMaxLead + 1u)) : 0u;
            const uint64_t step_due =
                step.wait_to(now, step_dl, step_dl + lead, kPeriod, false, field, brief);
            const uint64_t old_due =
                old.wait_to(now, old_dl, old_dl + lead, kPeriod, false, field, brief);
            if (step_due != old_due || step_dl != old_dl) {
                ok = false;
                break;
            }
            if (now < step_due)
                now = step_due;
            step_dl += kPeriod;
            old_dl += kPeriod;
        }
        check(ok, "pair false: wait_to and deadline match earlier rule");
    }

    // 6b. brief=true: wait_to and deadline match earlier rule across random series.
    {
        Lcg rng(0x94d049bb133111ebull);
        StepPacer step{};
        OldPacer old{};
        uint64_t now = 100000;
        uint64_t step_dl = 0;
        uint64_t old_dl = 0;
        bool ok = true;
        for (int i = 0; i < 500; ++i) {
            now += 2000u + (rng.next_u32() % 45000u);
            const bool pair = (rng.next_u32() & 1u) != 0;
            const bool field = (i & 1) == 0;
            if ((rng.next_u32() % 37u) == 0) {
                step_dl = 0;
                old_dl = 0;
            }
            if (i == 0) {
                uint64_t d = now;
                step.wait_to(now, d, d, kPeriod, true, true, false);
                now += 1000u;
            }
            const uint64_t lead = field ? (rng.next_u32() % (kMaxLead + 1u)) : 0u;
            const uint64_t step_due =
                step.wait_to(now, step_dl, step_dl + lead, kPeriod, pair, field, true);
            const uint64_t old_due =
                old.wait_to(now, old_dl, old_dl + lead, kPeriod, pair, field, true);
            if (step_due != old_due || step_dl != old_dl || step_due != now) {
                ok = false;
                break;
            }
            step_dl += kPeriod;
            old_dl += kPeriod;
        }
        check(ok, "brief true: wait_to and deadline match earlier rule");
    }

    // 6c. First call with deadline 0 returns now.
    {
        bool ok = true;
        for (int mask = 0; mask < 8; ++mask) {
            const bool pair = (mask & 1) != 0;
            const bool field = (mask & 2) != 0;
            const bool brief = (mask & 4) != 0;
            StepPacer step{};
            uint64_t deadline = 0;
            const uint64_t now = 1234567u + static_cast<uint64_t>(mask) * 100u;
            const uint64_t target = (mask & 1) ? now + 9000u : now - 9000u;
            const uint64_t due =
                step.wait_to(now, deadline, target, kPeriod, pair, field, brief);
            if (due != now || deadline != now)
                ok = false;
        }
        check(ok, "first call with deadline 0 returns now and sets deadline to now");
    }

    std::printf("test_steps: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
