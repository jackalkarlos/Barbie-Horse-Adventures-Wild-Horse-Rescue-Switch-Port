#!/usr/bin/env python3
"""Compare the specialized code on recorded WHR input, with the GIF sink isolated."""
import sys
import subprocess
import tempfile
from pathlib import Path
from whr_terrain import section, specialize

old = Path(sys.argv[1]).read_text()
body = section(old)
new = section(specialize(old))
assert new != body
cpp = r'''
#include "ps2/vu_ops.hpp"
#include <chrono>
#include <vector>
#include <random>
#include <algorithm>
#include <cstdio>
using namespace ps2;
using namespace ps2::vuops;
static unsigned hop_pc = ~0u;
static std::vector<unsigned> trace;
static unsigned char *current_mem;
static bool verify = true;
namespace ps2 {
std::uint8_t g_vu1_code[16384]{};
namespace vu {
Entry *g_entry;
std::atomic<bool> stop{false};
const std::atomic<bool> *g_stop = &stop;
void interpret(int, std::uint32_t pc) { hop_pc = pc; }
void late_stores(Kick &k, std::uint32_t idx, const StoreNote *, std::uint32_t t) {
    if (verify) trace.insert(trace.end(),{~0u,k.address,idx,t});
}
void kick(Kick &k, std::uint32_t limit) {
    if (verify) {
        trace.insert(trace.end(),{k.address,k.cycle,k.pc,k.sent,k.end,k.eop,limit});
        const auto pos=trace.size();
        trace.resize(pos+4096);
        std::memcpy(trace.data()+pos,current_mem,16384);
    }
    k.clear();
}
}
}
namespace before {
''' + body + '\n}\nnamespace after {\n' + new + r'''
}
struct Input {
    Vu0Regs r{};
    alignas(16) unsigned char mem[16384]{};
    vu::Entry entry{};
    unsigned char code[16384]{};
};
static void run(Input &s, bool opt) {
    current_mem = s.mem;
    s.entry.code=s.code;
    vu::g_entry = &s.entry;
    hop_pc = ~0u;
    trace.clear();
    if (opt) after::vu1_30D42FC54827A5A0(s.r,s.mem);
    else before::vu1_30D42FC54827A5A0(s.r,s.mem);
    s.entry.code=nullptr;
}
static bool same_entry(const vu::Entry &a, const vu::Entry &b) {
    const auto &x=a.packet, &y=b.packet;
    return a.pc==b.pc && a.cycle==b.cycle && x.address==y.address && x.cycle==y.cycle &&
        x.pc==y.pc && x.sent==y.sent && x.end==y.end && x.eop==y.eop &&
        a.q_wait==b.q_wait && a.p_wait==b.p_wait && (a.pending==b.pending ||
        (a.pending && b.pending && *a.pending==*b.pending &&
         std::memcmp(a.pending,b.pending,1u+2u*(*a.pending))==0));
}
static bool same(Input &a, Input &b, int i) {
    run(a,false);
    const auto prev=trace;
    unsigned hop=hop_pc;
    run(b,true);
    if (prev!=trace || hop!=hop_pc || std::memcmp(&a.r,&b.r,sizeof a.r) ||
        !same_entry(a.entry,b.entry) || std::memcmp(a.mem,b.mem,16384)) {
        std::fprintf(stderr,"Mismatch %d, trace %d hop %d entry %d regs %d mem %d\n",i,(prev!=trace),hop!=hop_pc,
           !same_entry(a.entry,b.entry),!!std::memcmp(&a.r,&b.r,sizeof a.r),!!std::memcmp(a.mem,b.mem,16384));
        for (unsigned j=0;j<sizeof a.r;++j) if (((unsigned char*)&a.r)[j]!=((unsigned char*)&b.r)[j]) {
            std::fprintf(stderr,"reg byte %u\n",j);
            break;
        }
        for (unsigned j=0;j<16384;++j) if (a.mem[j]!=b.mem[j]) {
            std::fprintf(stderr,"mem byte %u: %u vs %u\n",j,a.mem[j],b.mem[j]); break;
        }
        return false;
    }
    return true;
}
int main(int argc,char **argv) {
    auto *in=std::fopen(argv[1],"rb");
    if (!in) return 2;
    std::vector<Input> inputs;
    Input t;
    while (fread(&t.r,sizeof t.r,1,in)) {
        if (!fread(t.mem,16384,1,in) || !fread(&t.entry,sizeof t.entry,1,in) || !fread(t.code,16384,1,in)) return 2;
        t.entry.pending=nullptr;
        inputs.push_back(t);
    }
    if(inputs.empty()) return 2;
    std::mt19937 rand(37);
    unsigned tests=0;
    for (int mode=0; mode<5; ++mode) for (const auto &src:inputs) {
        Input a=src;
        if(mode==1) a.r.status &= ~0xC0u;
        if(mode==2) {
            a.entry.packet={unsigned(rand()&1023),1u,192u};
        }
        if(mode==3) {
            for(unsigned j=24;j<32;++j) for(auto &w:a.r.vf[j].w) w=rand();
        }
        if(mode==4) {
            for(auto& w:a.r.vf[31].w) w=0;
            for(auto& w:a.r.vf[30].w) w=0;
            for(auto& w:a.r.vf[29].w) w=0;
            for(auto& w:a.r.vf[28].w) w=0;
        }
        Input b=a;
        if (!same(a,b,tests++)) return 1;
    }
    std::printf("%u cases match, %zu field inputs\n",tests,inputs.size());
    verify=false;
    double times[2][13];
    // Interleave tests, restore exactly the same input and exclude copying it.
    for (unsigned i=0; i<26; ++i) {
        bool opt=(i&1)^((i>>1)&1);
        double ns=0;
        for (int j=0; j<3; ++j) for (auto &src:inputs) {
            Input a=src;
            auto start=std::chrono::steady_clock::now();
            run(a,opt);
            asm volatile("" : : "r"(&a) : "memory");
            ns+=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count();
        }
        times[opt][i/2]=ns/(3*inputs.size());
    }
    for (auto &r:times) std::sort(r,r+13);
    std::printf("median ns/call without rendering: original %.1f optimized %.1f\n",times[0][6],times[1][6]);
}
'''
with tempfile.TemporaryDirectory() as folder:
    tmp=Path(folder)
    (tmp/'test.cpp').write_text(cpp)
    subprocess.run(['clang++-19','-std=c++20','-stdlib=libc++','-mavx2','-ffp-contract=off','-O3','-Iruntime/include',
                    tmp/'test.cpp','-o',tmp/'test'],check=True)
    subprocess.run([tmp/'test',sys.argv[2]],check=True)
