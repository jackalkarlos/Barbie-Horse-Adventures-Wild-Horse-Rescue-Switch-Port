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
    // A single mild overrun should not discard a second scene. A fixed
    // 10% wait and full speed used to leave a 15 FPS target stuck forever.
    Controller recovery;
    recovery.drawn = 12;
    recovery.adjust(0.91, 0, 120000);
    recovery.adjust(1.11, 0.10, 120000);
    assert(recovery.target == 30);
    recovery.target = 15;
    for (int i=0; i<40; ++i) recovery.adjust(1.0, 0.10, 120000);
    assert(recovery.target == 30);
    Controller stalled;
    stalled.drawn = 4;
    stalled.target = 10;
    for (int i=0; i<100; ++i) stalled.adjust(0.88, 0, 55000);
    assert(stalled.target == 30);  // extra draws had zero marginal cost
    for (int i=0; i<4; ++i) stalled.adjust(0.80, 0, 55000);
    assert(stalled.target == 10);
    Controller costly;
    costly.drawn = 4;
    costly.target = 10;
    int probes = 0;
    for (int i=0; i<100; ++i) {
        const bool trial = costly.target > 10;
        probes += trial;
        costly.adjust(trial ? 0.77 : 0.88, 0, 55000);
    }
    assert(costly.target == 10 && probes > 0 && probes <= 5);
    Controller partial;
    partial.drawn = 4;
    partial.target = 10;
    for (int i=0; i<100; ++i) partial.adjust(partial.target > 16 ? 0.86 : 0.88, 0, 55000);
    assert(partial.target == 16);
    partial.adjust(0.90, 0, 1000);
    assert(partial.target == 30 && !partial.probe.baseline);
    Controller stats;
    for (unsigned i=0; i<=12; ++i) stats.decide(20, i, i*2, i*33367, i*10000, 0, i*5000, i*250);
    assert(stats.sample.avoided == 60000 && stats.sample.queue == 3000);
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
