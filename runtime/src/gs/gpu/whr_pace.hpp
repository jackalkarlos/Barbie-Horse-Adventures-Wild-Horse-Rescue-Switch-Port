#pragma once
#include <atomic>
#include <cstdint>

namespace whr {
// Cross-queue lifetime counter for deko3d fence waits (microseconds).
inline std::atomic<std::uint64_t> fence_us{0};

// WHR-Native 0.4.0 cadence monitor & optional adaptive present throttle.
// Adaptive throttling is OFF by default (WHR_ADAPTIVE=0) so no frames are
// dropped during gameplay or transitions at full clocks.
struct Cadence {
    double start = -1.0, rate = 0, wait = 0, drawn_rate = 0;
    std::uint64_t base = 0;
    unsigned ticks = 0, drawn = 0, bypass = 0, windows = 0;
    unsigned slow = 0, fast = 0, reduced_age = 0, since_output = 0;
    unsigned period = 0;  // 0 = all; 2 = every second; 3 = two of three
    bool report = false;

    bool tick(double now, std::uint64_t us, bool adaptive, bool overlay) {
        report = false;
        if (start < 0 || now < start || now - start > 2.5 || us < base) {
            *this = Cadence{};
            start = now;
            base = us;
        }
        if (now - start >= 1.0 && ticks) {
            rate = ticks / (now - start);
            drawn_rate = drawn / (now - start);
            wait = double(us - base) / (1000.0 * ticks);
            if (!adaptive || overlay) {
                period = slow = fast = reduced_age = since_output = 0;
            } else if (!period) {
                // Only throttle sustained GPU-bound rendering where almost every
                // tick is a new picture; never drop during slow loads or menus.
                const bool limited = wait >= 8.0 && rate < 54.0 && rate >= 15.0 && drawn * 5 >= ticks * 4;
                slow = limited ? slow + 1 : 0;
                if (slow >= 2) {
                    period = rate >= 32.0 ? 2 : 3;
                    slow = fast = reduced_age = since_output = 0;
                }
            } else {
                ++reduced_age;
                fast = (wait < 3.0 || rate < 14.0 || drawn * 3 < ticks) ? fast + 1 : 0;
                if (fast >= 2 || reduced_age >= 12) {
                    period = slow = fast = reduced_age = since_output = 0;
                } else if (rate < 28.0) {
                    period = 3;
                }
            }
            report = (++windows % 4 == 0);
            start = now;
            base = us;
            drawn = ticks = 0;
        }
        ++ticks;
        if (!adaptive || overlay || !period) {
            since_output = 0;
            return false;
        }
        if (++since_output < period) return false;
        since_output = 0;
        return true;
    }
};
}  // namespace whr
