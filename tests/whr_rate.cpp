// clang++ -std=c++20 -Iruntime/include tests/whr_rate.cpp -o rate && ./rate
#include "ps2/whr_rate.hpp"
#include <cassert>
#include <cstdio>

using namespace whr_rate;

struct Replay {
    Controller c;
    U64 tick = 0, now = 1, clock = 1, idle = 0, count = 0;
    U32 seq = 0;
    bool held = false;
    unsigned skips = 0, submissions = 0;

    void run(unsigned n, unsigned draw_cost, unsigned triangles) {
        unsigned consecutive = 0;
        while (n--) {
            if (seq) {
                const bool skip_submit = c.hold(20, seq, tick - 1);
                assert(skip_submit == held);
                assert(!c.hold(20, seq, tick - 1));
                if (!skip_submit) ++submissions;
            }
            held = c.decide(20, seq, tick, now, count, idle);
            if (held) {
                ++skips;
                ++consecutive;
                assert(consecutive <= 2);
            } else {
                consecutive = 0;
                count += triangles;
            }
            now += held ? 4000 : draw_cost;
            clock += 33367;
            if (clock > now) {
                idle += clock - now;
                now = clock;
            }
            tick += 2;
            ++seq;
        }
    }
};

int main() {
    Replay slow, menu, fast;
    slow.run(300, 66667, 24000);
    const unsigned old = slow.skips;
    const U64 start = slow.now;
    slow.run(300, 66667, 24000);
    assert(slow.skips > old && slow.submissions + slow.skips == slow.seq - !slow.held);
    const double speed = 300.0 * 33367.0 / double(slow.now - start);
    assert(speed >= 0.97 && speed < 1.04);
    std::printf("Steady workload 66.67 ms, speed %.3fx, draws %u/300\n", speed, 300 - (slow.skips - old));
    slow.run(480, 18000, 24000);
    assert(slow.c.target == 30);
    menu.run(300, 66667, 2400);
    fast.run(300, 30000, 24000);
    assert(!menu.skips && !fast.skips);
    Replay heavy;
    heavy.run(240, 390000, 24000);
    assert(heavy.c.target == 10 && heavy.skips > 120);
    assert(!heavy.c.decide(20, heavy.seq, heavy.tick, heavy.now + 1300000, heavy.count, heavy.idle));
    assert(heavy.c.target == 30);
    Replay changed;
    changed.run(96, 90000, 24000);
    assert(changed.c.target < 30);
    changed.run(36, 90000, 2200);
    assert(changed.c.target == 30);
    changed.run(120, 65000, 9000);
    assert(changed.c.target < 30);
    assert(!changed.c.hold(99, changed.seq, changed.tick));
    assert(!changed.c.decide(99, 0, changed.tick, changed.now, 0, changed.idle));
    assert(changed.c.target == 30);
    assert(!changed.c.decide(99, 1, 2, changed.now + 300000, 24000, changed.idle));
    assert(changed.c.target == 30);
    assert(deadline(0, 2500, 100) == 2500);
    assert(deadline(1000, 1220, 100) == 1100);
    assert(deadline(1100, 1225, 100) == 1200);
    assert(deadline(1200, 1280, 100) == 1300);
    assert(deadline(1000, 5000, 100) == 5000);
    std::puts("WHR simulation, paired submissions, recovery, menu, resets and deadlines OK");
}
