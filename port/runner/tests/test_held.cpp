#include <cstdint>
#include <cstdio>

#include "lb_held.inc"

namespace {

int g_failures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
    }
}

// The order in the running game (LB-06, log of 60a9d2d on the reference laptop):
// the picture's lines begin, the picture is shown, and only then the game counts
// the refresh. The game loop names its next start either before the lines begin
// (little to do) or while they run (a big battle, `late`).
void test_steady(int mode, uint32_t first_vb, int frames, bool late) {
    HeldPicture hp{};
    uint32_t vblank = first_vb;
    uint32_t pass_start = first_vb;
    int skips = 0;
    int holds = 0;
    bool prev_held = false;

    for (int i = 0; i < frames; ++i) {
        if (!late && vblank == pass_start + 1u) pass_start += 2u;
        const bool skipped = hp.ahead(true, true, vblank, pass_start, mode);
        if (late && vblank == pass_start + 1u) pass_start += 2u;
        const bool rule_hold = lb_held_parity(vblank, pass_start, mode);
        const bool paced_as_held = hp.will_hold(rule_hold);
        const bool actual_hold = hp.settle(rule_hold);
        check(paced_as_held == actual_hold, "the pacing knows which picture is really shown");

        check(actual_hold == rule_hold, "steady: settled hold matches old rule");
        if (skipped) check(rule_hold, "steady: every skipped picture is held by old rule");
        if (!rule_hold) check(!skipped, "steady: no shown picture is ever skipped");
        check(!(prev_held && actual_hold), "steady: no consecutive held pictures");

        if (skipped) ++skips;
        if (actual_hold) ++holds;
        prev_held = actual_hold;
        ++vblank;
    }

    check(skips == frames / 2, "steady: exactly every second picture is skipped");
    check(holds == frames / 2, "steady: exactly half of pictures are held");
}

void test_three_vblank_pass(int mode, uint32_t first_vb, bool late, bool expect_override) {
    const uint32_t passes[] = {
        first_vb,       first_vb + 2u,  first_vb + 4u,  first_vb + 7u,
        first_vb + 9u,  first_vb + 11u, first_vb + 13u, first_vb + 15u,
    };
    constexpr int kNumPasses = 8;
    constexpr int kFrames = 14;

    HeldPicture hp{};
    uint32_t vblank = first_vb;
    uint32_t pass_start = passes[0];
    int next_idx = 1;
    const auto next_start = [&] {
        if (next_idx < kNumPasses && vblank == passes[next_idx] - 1u) pass_start = passes[next_idx++];
    };

    bool prev_held = false;
    bool prev_rule_hold = false;
    bool prev_skipped_override = false;
    int late_events = 0;
    int pending_late = 0;
    int max_pending_late = 0;
    int override_count = 0;
    int rule_shows = 0;
    int actual_shows = 0;
    bool shown_at[kFrames] = {};

    for (int i = 0; i < kFrames; ++i) {
        if (!late) next_start();
        const bool skipped = hp.ahead(true, true, vblank, pass_start, mode);
        if (late) next_start();
        const bool rule_hold = lb_held_parity(vblank, pass_start, mode);
        const bool paced_as_held = hp.will_hold(rule_hold);
        const bool actual_hold = hp.settle(rule_hold);
        check(paced_as_held == actual_hold, "the pacing knows which picture is really shown");
        shown_at[i] = !actual_hold;

        if (skipped) check(actual_hold, "3vb: skipped picture must settle as held");
        check(!(prev_skipped_override && actual_hold),
              "3vb: hold must not follow a skip that the rule would have shown");
        check(!(prev_held && actual_hold && !(prev_rule_hold && rule_hold)),
              "3vb: no two held pictures in a row caused by a skip");

        if (!rule_hold && actual_hold) {
            ++late_events;
            check(pending_late == 0, "3vb: overlapping late pictures");
            pending_late = 1;
        } else if (pending_late > 0) {
            if (!actual_hold) {
                pending_late = 0;
            } else {
                ++pending_late;
            }
        }
        if (pending_late > max_pending_late) max_pending_late = pending_late;
        check(pending_late <= 1, "3vb: picture late by more than one frame");

        if (skipped && !rule_hold) ++override_count;
        if (!rule_hold) ++rule_shows;
        if (!actual_hold) ++actual_shows;

        prev_skipped_override = skipped && !rule_hold;
        prev_held = actual_hold;
        prev_rule_hold = rule_hold;
        ++vblank;
    }

    check(pending_late == 0, "3vb: late picture was never uploaded");
    check(max_pending_late <= 1, "3vb: at most one frame late");
    check(late_events <= 1, "3vb: at most one picture is late");
    check(actual_shows == rule_shows, "3vb: same total shown pictures as old rule");
    if (expect_override) {
        check(override_count == 1 && late_events == 1, "3vb: expected late skip override");
    }

    if (first_vb == 100u && mode == 2 && late) {
        // Passes at 104 and 107: 105 shown, 106 skipped/held, 107 drawn and uploaded, 108 shown.
        check(shown_at[5] && !shown_at[6] && shown_at[7] && shown_at[8],
              "3vb mode 2: 107 uploads after 106 skip overrode show");
    }
}

// Counter, start of the game loop's pass and the old rule's answer, as logged in a battle.
void test_logged_order() {
    const struct {
        uint32_t vblank, pass_start;
        bool hold;
    } logged[] = {
        {2326u, 2326u, false}, {2327u, 2328u, true}, {2328u, 2328u, false}, {2329u, 2330u, true},
        {2330u, 2330u, false}, {2331u, 2332u, true}, {2332u, 2332u, false}, {2333u, 2334u, true},
    };
    HeldPicture hp{};
    for (const auto& f : logged) {
        const bool skipped = hp.ahead(true, true, f.vblank, f.pass_start, 1);
        check(lb_held_parity(f.vblank, f.pass_start, 1) == f.hold, "logged: the rule gives the logged answer");
        check(skipped == f.hold, "logged: a held picture is not drawn, a shown one is");
        check(hp.settle(f.hold) == f.hold, "logged: what is shown stays the same");
    }
}

void test_guards_and_range() {
    for (int mode = 0; mode <= 2; ++mode) {
        for (int offset = -4; offset <= 5; ++offset) {
            const uint32_t vb_now = static_cast<uint32_t>(100 + offset);
            HeldPicture hp_dis{};
            check(!hp_dis.ahead(false, true, vb_now, 100u, mode), "not engaged never skips");
            HeldPicture hp_no{};
            check(!hp_no.ahead(true, false, vb_now, 100u, mode), "not allowed never skips");
            if (mode == 0) {
                HeldPicture hp_m0{};
                check(!hp_m0.ahead(true, true, vb_now, 100u, 0), "mode 0 never skips");
            }
        }
    }

    const int out_of_range[] = {-100, -5, -4, 5, 6, 100};
    for (int d : out_of_range) {
        const uint32_t vb_next = static_cast<uint32_t>(100 + d);
        for (int mode = 1; mode <= 2; ++mode) {
            check(!lb_held_parity(vb_next, 100u, mode), "outside -3..4 parity is false");
            HeldPicture hp{};
            check(!hp.ahead(true, true, vb_next, 100u, mode), "outside -3..4 never skips");
        }
    }

    check(lb_held_parity(97u, 100u, 1), "d=-3 mode 1 holds");
    check(!lb_held_parity(97u, 100u, 2), "d=-3 mode 2 shows");
    check(!lb_held_parity(104u, 100u, 1), "d=4 mode 1 shows");
    check(lb_held_parity(104u, 100u, 2), "d=4 mode 2 holds");
    {
        HeldPicture hp1{};
        check(hp1.ahead(true, true, 97u, 100u, 1), "d=-3 mode 1 skips");
        HeldPicture hp2{};
        check(hp2.ahead(true, true, 104u, 100u, 2), "d=4 mode 2 skips");
    }

    // settle() returns true for a skipped picture even if the rule says no,
    // and forces the next drawn picture to upload.
    {
        HeldPicture hp{};
        check(hp.ahead(true, true, 101u, 100u, 1), "setup skip for settle(false)");
        check(hp.settle(false), "settle(false) returns true for skipped picture");
        check(!hp.skip && hp.last_held, "settle clears skip and records last_held");
        check(!hp.ahead(true, true, 102u, 103u, 1), "next frame after skip is drawn");
        check(!hp.settle(true), "next drawn picture uploads after skip overrode show");
        check(!hp.last_held, "uploaded picture clears last_held");
    }

    // A skip that agreed with the rule does not suppress a natural rule hold next frame.
    {
        HeldPicture hp{};
        check(hp.ahead(true, true, 101u, 100u, 1), "setup skip for settle(true)");
        check(hp.settle(true), "settle(true) returns true for skipped picture");
        check(!hp.ahead(true, true, 102u, 103u, 1), "next frame after hold is drawn");
        check(hp.settle(true), "agreed skip does not override a subsequent rule hold");
    }
}

}  // namespace

int main() {
    for (int mode = 1; mode <= 2; ++mode) {
        test_steady(mode, 100u, 20, true);
        test_steady(mode, 100u, 20, false);
        test_steady(mode, 0xFFFFFFFCu, 12, true);
        test_steady(mode, 0xFFFFFFFCu, 12, false);
    }

    test_three_vblank_pass(1, 100u, false, false);
    test_three_vblank_pass(1, 100u, true, false);
    test_three_vblank_pass(2, 100u, false, false);
    test_three_vblank_pass(2, 100u, true, true);
    test_three_vblank_pass(1, 0xFFFFFFFAu, true, false);
    test_three_vblank_pass(2, 0xFFFFFFFAu, true, true);

    test_logged_order();
    test_guards_and_range();

    return g_failures ? 1 : 0;
}
