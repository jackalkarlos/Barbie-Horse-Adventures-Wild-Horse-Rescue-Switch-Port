#!/usr/bin/env python3
"""Compare WHR 5A12/412/512 stream decoding with per-register writes on CPU."""
from pathlib import Path
import subprocess
import tempfile

gs = Path('runtime/src/gs/gs.cpp').read_text()
kick = gs[gs.index('[[gnu::always_inline]] static inline void kick(bool draw)'):gs.index('\nvoid write(std::uint32_t reg,')]
one = gs[gs.index('[[gnu::always_inline]] static inline void packed_one'):gs.index('\nvoid write_packed(')]
fog = next(s for s in gs.splitlines() if 'case 0xA: s.fog =' in s)
fast = gs[gs.index('void write_packed_run('):gs.index('    // Any other run of RGBAQ')]
cpp = r'''
#include "gs/gs.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
namespace packet_test {
using namespace ps2;
using ps2::gs::State;
using ps2::gs::Vertex;
State g_state;
std::uint64_t g_primitives, g_writes[128];
std::vector<Vertex> output;
unsigned batches=0;
bool cpu_raster(){return false;}
bool gpu_on(){return true;}
bool gsseq(){return false;}
namespace trace {bool any(){return false;} bool draw(const State&, int){return true;}}
namespace raster {void draw(const State&,const Vertex*,int){std::abort();}}
namespace gpu {
void draw(const State&, const Vertex *v, int n){output.insert(output.end(),v,v+n);}
void draw_tris(const State &s,const Vertex *v,int n,const std::uint32_t *starts=nullptr){
    ++batches;
    for(int i=0;i<n;++i) draw(s,v+(starts?starts[i]:3*i),3);
}
}
static void write_packed_generic(std::uint32_t reg, const Reg128 &q) {
    State &s=g_state;
    switch(reg) {
''' + fog + r'''
    default: std::abort();
    }
}
''' + kick + one + fast + r'''
#endif
    std::abort();
}
bool equal(const Vertex &a,const Vertex &b){
    return a.x==b.x && a.y==b.y && a.z==b.z && a.u==b.u && a.v==b.v && a.f==b.f &&
           a.r==b.r && a.g==b.g && a.b==b.b && a.a==b.a &&
           !std::memcmp(&a.s,&b.s,4) && !std::memcmp(&a.t,&b.t,4) && !std::memcmp(&a.q,&b.q,4);
}
int verify(){
    std::mt19937 rand(109);
    for(unsigned i=0;i<18000;++i){
        State init{};
        init.prim=3+(i%3); init.count=(i/3)%4;
        init.uv=rand(); init.fog=std::uint64_t(rand())<<32;
        for(int j=0;j<3;++j){init.queue[j].x=rand()&65535; init.queue[j].g=rand();}
        const unsigned id=(i/12)%3;
        const unsigned regs=id==0?0x5a12:id==1?0x412:0x512;
        const unsigned nr=id==0?4:3, count=(3+rand()%60)*nr+(i/36)%nr;
        Reg128 input[256];
        for(unsigned k=0;k<count;++k) for(auto &x:input[k].w) x=rand();
        auto reset=[&](){g_state=init; g_primitives=0; std::memset(g_writes,0,sizeof g_writes); output.clear();};
        reset();
        for(unsigned k=0;k<count;++k) packed_one((regs>>(4*(k%nr)))&15,input[k]);
        State ref=g_state;
        auto expected=output;
        auto n=g_primitives;
        std::uint64_t writes[128];
        std::memcpy(writes,g_writes,sizeof writes);
        reset();
        write_packed_run(reinterpret_cast<const std::uint8_t*>(input),count,regs,nr,0);
        bool ok=n==g_primitives && !std::memcmp(writes,g_writes,sizeof writes) &&
            expected.size()==output.size() && ref.count==g_state.count &&
            ref.st==g_state.st && ref.fog==g_state.fog && ref.rgbaq==g_state.rgbaq &&
            !std::memcmp(&ref.q,&g_state.q,4);
        for(int j=0;j<3;++j)ok&=equal(ref.queue[j],g_state.queue[j]);
        for(unsigned j=0;ok && j<expected.size();++j)ok&=equal(expected[j],output[j]);
        if(!ok){std::fprintf(stderr,"Mismatch %u, %x, prim %llu, count %u, queued %d\n",i,regs,
                           (unsigned long long)init.prim,count,init.count);return 1;}
    }
    std::printf("18000 packet tests passed, %u nonempty batches\n",batches);
    return batches ? 0 : 1;
}
}
int main(){return packet_test::verify();}
'''
with tempfile.TemporaryDirectory() as tmpdir:
    tmp = Path(tmpdir)
    (tmp/'check.cpp').write_text(cpp)
    subprocess.run(['clang++-19','-std=c++20','-stdlib=libc++','-O2','-DPS2_GPU',
                    '-Iruntime/include','-Iruntime/src',tmp/'check.cpp','-o',tmp/'check'], check=True)
    subprocess.run([tmp/'check'],check=True)

