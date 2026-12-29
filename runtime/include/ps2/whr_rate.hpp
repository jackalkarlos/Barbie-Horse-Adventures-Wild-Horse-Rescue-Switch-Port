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

inline U64 slept_us = 0;

struct Sample {
    U64 frame, fields, wall_us, idle_us, shapes;
    unsigned updates, drawn, target;
    double speed;
};

struct Controller {
    U64 frame0 = 0, time0 = 0, prim0 = 0, wait0 = 0, last_time = 0, last_frame = 0;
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

    void adjust(double speed, double idle, U64 shapes) {
        // The title screen draws about 2,400 shapes per picture. The stables
        // draw over 10,000. Leave light scenes at the original cadence.
        if (!drawn || shapes < 4800ull * drawn) {
            target = 30;
            credit = spare = 0;
        } else if (speed < 0.945) {
            // Reserve some CPU time for simulation and audio on skipped draws.
            const double factor = std::clamp((speed - 0.10) / 0.90, 0.33, 0.95);
            target = std::clamp(static_cast<unsigned>(target * factor + 0.5), 10u, 30u);
            spare = 0;
        } else if (speed >= 0.98 && idle > 0.14 && target < 30) {
            if (++spare >= 3) {
                target = std::min(30u, target + (idle > 0.35 ? 4u : 2u));
                spare = 0;
            }
        } else {
            spare = 0;
        }
    }

    // Called once per completed simulation update, never in the timer spin.
    bool decide(U32 object, U32 sequence, U64 field, U64 now, U64 shapes, U64 waited) {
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
            sample = {field, fields, wall, idle, shapes - prim0, updates, drawn, target, speed};
            frame0 = field;
            time0 = now;
            prim0 = shapes;
            wait0 = waited;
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
        if (f) std::fprintf(f, "frame fields wall_ms wait_ms shapes updates draws next_target speed\n");
        return f;
    }();
    if (!log) return;
    std::fprintf(log, "%llu %llu %.2f %.2f %llu %u %u %u %.3f\n",
                 static_cast<unsigned long long>(s.frame), static_cast<unsigned long long>(s.fields),
                 double(s.wall_us) / 1000.0, double(s.idle_us) / 1000.0,
                 static_cast<unsigned long long>(s.shapes), s.updates, s.drawn, s.target, s.speed);
    static unsigned lines = 0;
    if ((lines++ & 3u) == 0) std::fflush(log);
}

inline bool skip(U32 object, U32 sequence) {
    if (!enabled()) return false;
    using namespace std::chrono;
    const U64 now = duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
    const bool result = control.decide(object, sequence, ps2::frames_run(), now,
                                       ps2::primitives_drawn(), slept_us);
    if (control.sample.fields) report(control.sample);
    return result;
}

inline bool hold(U32 object, U32 sequence) {
    return enabled() && control.hold(object, sequence, ps2::frames_run());
}
}  // namespace whr_rate
