#!/usr/bin/env python3
"""Differential test of the E117 transform. Isolate VU arithmetic from the GIF renderer."""
import subprocess
import tempfile
import sys
from pathlib import Path
from whr_vu import specialize

with tempfile.TemporaryDirectory() as folder:
    tmp = Path(folder)
    source = Path(sys.argv[1]).read_text()
    a = source.index('template <bool kSticky>\nPS2_VU_BODY void vu1_E117E9CBE48BE337_b')
    b = source.index('\ntemplate <bool kSticky>',a+30)
    body = source[a:b]
    if 'whr_column' in body:
        raise ValueError('pass the original generated file')
    cpp = r'''
#include "ps2/vu_ops.hpp"
#include <chrono>
#include <random>
#include <algorithm>
#include <cstdio>
using namespace ps2;
using namespace ps2::vuops;
namespace ps2 {
std::uint8_t g_vu1_code[16384]{};
namespace vu {
Entry *g_entry;
std::atomic<bool> stop{false};
const std::atomic<bool> *g_stop = &stop;
void interpret(int, std::uint32_t) { std::abort(); }
void late_stores(Kick &, std::uint32_t, const StoreNote *, std::uint32_t) { std::abort(); }
void kick(Kick &k, std::uint32_t) { k.clear(); }
}
}
namespace base {
''' + body + '\n}\nnamespace opt {\n' + specialize(body) + r'''
}
struct Sample {
    Vu0Regs r{};
    alignas(16) unsigned char mem[16384]{};
    vu::Entry start{};
};
void prepare(Sample &s, std::mt19937 &rng, int n, unsigned start, unsigned status) {
    for (auto &vf : s.r.vf) for(auto &x : vf.w) x = rng();
    for (auto &x : s.mem) x = rng();
    s.r.status = status;
    s.r.vi[14] = start;
    s.start.pc = 192;
    unsigned base = ((start+3) & 1023) * 16;
    std::memcpy(s.mem+base, &n, 2);
}
void run(Sample &s, bool opt) {
    vu::g_entry = &s.start;
    if (opt) opt::vu1_E117E9CBE48BE337(s.r,s.mem);
    else base::vu1_E117E9CBE48BE337(s.r,s.mem);
}
int main() {
    std::mt19937 rng(42);
    for (int i=0;i<4096;++i) {
        Sample a;
        for(auto &x : g_vu1_code) x = rng();
        prepare(a,rng,2+(i%239),rng()&1023u,rng());
        Sample b=a;
        run(a,false);
        run(b,true);
        if (std::memcmp(a.mem,b.mem,sizeof a.mem) || std::memcmp(&a.r,&b.r,sizeof a.r) ||
            std::memcmp(&a.start,&b.start,sizeof a.start)) {
            std::fprintf(stderr, "Mismatch on %d\n",i);
            return 1;
        }
    }
    std::puts("4096 E117 differential cases passed");
    // Same 64 vertices each iteration. Report medians from interleaved trials.
    Sample init;
    prepare(init,rng,64,0,0xc0);
    for(auto &vf : init.r.vf) for(auto &x : vf.w) x = 0x3f000000u | (rng()&0x7fffffu);
    double results[2][11];
    for(int i=0; i<22; ++i) {
        const bool changed = (i & 1) != 0;
        auto t = std::chrono::steady_clock::now();
        for(int j=0; j<20000; ++j) {
            Sample s = init;
            run(s,changed);
            asm volatile ("" : : "r"(&s) : "memory");
        }
        results[changed][i/2] = std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-t).count()/20000;
    }
    for(auto &r : results) std::sort(r,r+11);
    std::printf("median ns including reset: old %.2f new %.2f\n",results[0][5],results[1][5]);
}
'''
    (tmp/'test.cpp').write_text(cpp)
    subprocess.run(['clang++-19','-std=c++20','-stdlib=libc++','-mavx2','-ffp-contract=off','-O3','-Iruntime/include',
                    tmp/'test.cpp','-o',tmp/'test'],check=True)
    subprocess.run([tmp/'test'],check=True)
