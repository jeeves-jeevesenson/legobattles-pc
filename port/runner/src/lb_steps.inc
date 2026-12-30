// Requires <cstdint> to be included before this file.

struct StepPacer {
    uint64_t shown = 0;   // when the last new battle picture was due

    uint64_t wait_to(uint64_t now, uint64_t& deadline, uint64_t target,
                     uint64_t period, bool pair, bool field, bool brief) {
        uint64_t due = target;
        if (deadline == 0 || brief) {
            deadline = now;
            due = now;
        } else if (now > target) {
            if (!pair) {
                deadline = now;
                due = now;
            } else {
                const uint64_t cap = period * 2u;
                if (now > deadline && now - deadline > cap)
                    deadline = now - cap;
                due = now;
            }
        }
        if (pair && field && !brief && shown != 0) {
            const uint64_t least = shown + (period * 8u) / 5u;
            if (least > due && least - due <= period * 2u)
                due = least;
        }
        if (!pair)
            shown = 0;
        else if (field)
            shown = due;
        return due;
    }
};
