#pragma once
// WHR NTSC: the simulation runs every other field. Only the EE thread accesses
// this state. A draw builds the list that the NEXT update normally submits.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ps2 {
struct Cpu;
namespace kernel {
void whr_clock_wait(Cpu &);
extern std::uint64_t whr_skipped_polls;
}
std::uint64_t frames_run();
std::uint64_t primitives_drawn();
}

namespace whr_rate {
using U64 = std::uint64_t;
using U32 = std::uint32_t;

inline bool enabled() {
    static const bool on = [] {
        const char *mode = std::getenv("WHR_GAME_RATE");
        const char *fast = std::getenv("WHR_60FPS");
        return mode && std::strcmp(mode, "1") == 0 && !(fast && *fast == '1');
    }();
    return on;
}

// Preserve a bounded amount of lateness after a costly refresh. Resetting
// the deadline after only two fields adds a full wait to the cheaper field.
inline U64 deadline(U64 last, U64 now, U64 period) {
    if (!last || now > last + period * 10) return now;
    const U64 next = last + period;
    return now > next + period * 5 ? now - period * 5 : next;
}

inline U64 slept_us = 0, queue_us = 0;

struct Sample {
    U64 frame, fields, wall_us, idle_us, shapes;
    unsigned updates, drawn, target;
    double speed;
    U64 avoided, queue;
};

struct Controller {
    U64 frame0 = 0, time0 = 0, prim0 = 0, wait0 = 0, last_time = 0, last_frame = 0;
    U64 polls0 = 0, queue0 = 0;
    U32 owner = 0, serial = 0;
    unsigned updates = 0, drawn = 0, target = 30, credit = 0, spare = 0;
    bool pending = false, valid = false;
    Sample sample{};

    // A pause, load, different scene object or a counter jump invalidates
    // a deferred decision. Never suppress a second submission for one skip.
    bool hold(U32 object, U32 sequence, U64 field) {
        const bool match = pending && owner == object && sequence == serial + 1u &&
                           field >= last_frame && field - last_frame <= 3;
        pending = false;
        return match;
    }

    // Some updates spend the same time in non-drawing work at 10 and
    // 15 draws/s. At the minimum, measure the effect of preparing roughly
    // one extra list per window. Compare every trial with the original
    // baseline so the tolerated slowdown cannot compound across steps.
    struct Probe {
        double baseline = 0, sum = 0;
        unsigned windows = 0, accepted = 10, retry = 0;
        bool tune(unsigned &target, double speed) {
            if (!baseline) {
                if (retry) {
                    --retry;
                    return false;
                }
                if (target != 10 || speed < 0.80 || speed > 0.96) {
                    *this = {};
                    return false;
                }
                if (windows && (speed < sum / windows - 0.035 || speed > sum / windows + 0.035))
                    *this = {};
                sum += speed;
                if (++windows < 4) return false;
                baseline = sum / windows;
                sum = 0;
                windows = 0;
                target = 13;
                return true;
            }
            if (speed >= 0.985) {
                *this = {};
                return false;
            }
            sum += speed;
            ++windows;
            if (speed < baseline * 0.95 || (windows == 3 && sum < 3 * baseline * 0.985)) {
                if (accepted == target || speed < baseline * 0.90) {
                    target = 10;
                    *this = {};
                } else {
                    target = accepted;
                    sum = 0;
                    windows = 0;
                    if (target == 10) *this = {};
                }
                retry = 20;
                return true;
            }
            if (retry) --retry;
            if (windows == 3) {
                baseline = std::max(baseline, sum / windows);
                sum = 0;
                windows = 0;
                accepted = target;
                if (!retry) target = std::min(30u, target + 3);
            }
            return true;
        }
    } probe;

    // One window is only twelve updates. A single extra draw in that
    // interval can look like a 10% overload. Combine adjacent timings for
    // small changes and react to large overruns without waiting.
    double last_cost = 0.0, last_idle = 0.0;
    void adjust(double speed, double idle, U64 shapes) {
        if (!drawn || shapes < 4800ull * drawn) {
            probe = {};
            target = 30;
            credit = spare = 0;
            last_cost = last_idle = 0;
            return;
        }
        if (probe.tune(target, speed)) {
            spare = 0;
            last_cost = last_idle = 0;
            return;
        }
        const double cost = 1.0 / std::max(0.01, speed);
        const bool first = last_cost == 0;
        const double pace = first ? speed : 2.0 / (cost + last_cost);
        const double headroom = first ? idle : (idle + last_idle) * 0.5;
        last_cost = cost;
        last_idle = idle;
        const unsigned before = target;
        if (speed < 0.80 || (!first && pace < 0.96 && speed < 0.99)) {
            const double effective = speed < 0.80 ? speed : pace;
            const double factor = std::clamp((effective - 0.10) / 0.90, 0.33, 0.96);
            target = std::clamp(static_cast<unsigned>(target * factor + 0.5), 10u, 30u);
            spare = 0;
        } else if (pace >= 0.985 && speed >= 0.965 && target < 30) {
            // The old 14% sleep requirement could leave the target low
            // indefinitely after one expensive camera angle.
            ++spare;
            if (!first && headroom >= 0.06 && spare >= 2) {
                const auto extra = static_cast<unsigned>(target * headroom * 0.8 + 0.5);
                target = std::min(30u, target + std::clamp(extra, 1u, 5u));
            } else if (spare >= 5 && pace >= 0.995) {
                ++target;
            }
        } else {
            spare = 0;
        }
        if (target != before) {
            spare = 0;
            last_cost = last_idle = 0;
        }
    }

    // Called once per completed simulation update, never in the timer spin.
    bool decide(U32 object, U32 sequence, U64 field, U64 now, U64 shapes, U64 waited,
                U64 polls = 0, U64 queued = 0) {
        // A single high-cost draw can exceed 250 ms in software. A pause
        // should clear the estimator, repeated slow frames should not.
        sample = {};
        if (!valid || object != owner || sequence != serial + 1u ||
            field < last_frame || field - last_frame > 4 || now < last_time ||
            now - last_time > 1000000 || shapes < prim0 || waited < wait0) {
            *this = {};
            valid = true;
            frame0 = field;
            time0 = now;
            prim0 = shapes;
            wait0 = waited;
            polls0 = polls;
            queue0 = queued;
        }
        owner = object;
        serial = sequence;
        last_time = now;
        last_frame = field;
        const U64 fields = field - frame0;
        if (fields >= 24 && now > time0) {
            const U64 wall = now - time0;
            const U64 idle = std::min(wall, waited - wait0);
            const double speed = double(fields) * (1001000.0 / 60.0) / double(wall);
            adjust(speed, double(idle) / double(wall), shapes - prim0);
            sample = {field, fields, wall, idle, shapes - prim0, updates, drawn, target, speed,
                      polls - std::min(polls0, polls), queued - std::min(queue0, queued)};
            frame0 = field;
            time0 = now;
            prim0 = shapes;
            wait0 = waited;
            polls0 = polls;
            queue0 = queued;
            updates = drawn = 0;
        }
        ++updates;
        credit += target;
        pending = credit < 30;
        if (!pending) {
            credit -= 30;
            ++drawn;
        }
        return pending;
    }
};

inline Controller control;

inline void report(const Sample &s) {
    static std::FILE *log = []() -> std::FILE * {
        const char *path = std::getenv("WHR_SPEED_LOG");
        auto *f = (path && *path) ? std::fopen(path, "w") : nullptr;
        if (f) std::fprintf(f, "frame fields wall_ms wait_ms shapes updates draws next_target speed idle_polls queue_ms\n");
        return f;
    }();
    if (!log) return;
    std::fprintf(log, "%llu %llu %.2f %.2f %llu %u %u %u %.3f %llu %.2f\n",
                 static_cast<unsigned long long>(s.frame), static_cast<unsigned long long>(s.fields),
                 double(s.wall_us) / 1000.0, double(s.idle_us) / 1000.0,
                 static_cast<unsigned long long>(s.shapes), s.updates, s.drawn, s.target, s.speed,
                 static_cast<unsigned long long>(s.avoided), double(s.queue) / 1000.0);
    static unsigned lines = 0;
    if ((lines++ & 3u) == 0) std::fflush(log);
}

inline bool skip(U32 object, U32 sequence) {
    if (!enabled()) return false;
    using namespace std::chrono;
    const U64 now = duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
    const bool result = control.decide(object, sequence, ps2::frames_run(), now,
                                       ps2::primitives_drawn(), slept_us,
                                       ps2::kernel::whr_skipped_polls, queue_us);
    if (control.sample.fields) report(control.sample);
    return result;
}

inline bool hold(U32 object, U32 sequence) {
    return enabled() && control.hold(object, sequence, ps2::frames_run());
}
}  // namespace whr_rate
