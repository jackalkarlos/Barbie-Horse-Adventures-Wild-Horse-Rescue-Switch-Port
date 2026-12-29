#!/bin/bash
# PC-only native surface test. No deko3d sampling or native presentation.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p "$1"
d=$(realpath "$1")
disc=$(realpath "$2")
# "-" starts from disc. Capture every frame across the first logo upload.
state_args=()
every=5
if [ "$3" = - ]; then
    every=1
else
    state_args=(--load-state "$(realpath "$3")")
fi
end=$4
shift 4
mkdir -p "$d/off" "$d/on"
python3 - "$d/check.cpp" <<'PY'
import sys
from pathlib import Path
p = Path('runtime/src/gs/gpu/gpu.cpp').read_text()
p = p.replace('#if defined(__SWITCH__) && defined(PS2_DEKO3D_RENDER)\n#define WHR_DEKO_NATIVE', '#if 1\n#define WHR_DEKO_NATIVE',1)
p = p.replace('g_hw_slots > 1 && g_surface && g_scale', 'g_hw_slots > 1 && g_scale')
p = p.replace('!g_options.widescreen || !g_surface_width || !g_surface_height || g_surface_width * 9 != g_surface_height * 16 ||','')
# Match present()'s read-only sync for both runs. No surface in a headless runner.
a = p.index('bool display_async(const DisplaySource &src')
b = p.index('const std::uint32_t param = display_params(src, 0);',p.index('bool display(const DisplaySource &src',a))
p = p[:a]+p[a:b].replace('flush_all();','flush_all(true);')+p[b:]
p = p.replace('const std::uint32_t param = display_params(src, 0);',r'''
    std::fprintf(stderr, "[audit] slot %d TMU %llu/%llu raw %llu swizzle %llu/%llu\n", whr_display_slot(src), whr_tmu_hits, whr_runs, whr_raw_hits, whr_omitted, whr_upload_total);
    const std::uint32_t param = display_params(src, 0);''')
p += '''
extern "C" bool whrBindTexture(WGPURenderPassEncoder, WGPUBuffer, std::uint32_t, std::uint32_t, std::uint32_t, bool) { return true; }
extern "C" void whrBlitImage(WGPUCommandEncoder, WGPUTextureView, WGPUTextureView, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) { std::abort(); }
'''
Path(sys.argv[1]).write_text(p)
PY
clang++-19 -DPS2_GPU -Irecomp -Iruntime/include -Iruntime/src/gs/gpu -Ithird_party/wgpu-native/include -stdlib=libc++ -mavx2 -ffp-contract=off -O1 -DNDEBUG -std=gnu++20 -o "$d/check.o" -c "$d/check.cpp"
clang++-19 -DPS2_GPU -Irecomp -Iruntime/include -Ithird_party/wgpu-native/include -stdlib=libc++ -mavx2 -ffp-contract=off -O3 -DNDEBUG -std=gnu++20 -o "$d/gs.o" -c runtime/src/gs/gs.cpp
cd build/native-WHR
cmd=$(ninja -t commands ps2run|tail -1|sed "s@-o ps2run@$d/check.o $d/gs.o -o $d/check@")
eval "$cmd"
cd "$d"
export PS2_GS_HW_PARTIAL=0 PS2_HW_DEC_GENERIC=3 PS2_IOP_AOT=1 PS2_NO_DEINTERLACE=1 PS2_SPU_CORE=2 WHR_60FPS=${WHR_60FPS:-0}
export PS2_LOOK=0 PS2_GS_HW=1 PS2_GS_HW_KEEP16=1 PS2_GS_HW_KEEP24=1 PS2_GS_HW_SLOTS=8 PS2_HW_DECODE=1 PS2_HW_DECODE_KEEP=16 PS2_GS_HW_LAZY_Z=1 PS2_GS_HW_SCISSOR_LOAD=1 PS2_GS_HW_ZFMT=auto PS2_LAZY_CLUT=1 PS2_SUBMIT_ONCE=1 PS2_GPU_UPLOAD_BLOCKS_HW=1 LP_NUM_THREADS=3
for i in off on; do
    k=0; slots=16
    if [ "$i" = on ]; then k=1; slots=8; fi
    PS2_GS_HW_SLOTS=$slots WHR_SURFACES=$k WHR_NATIVE_GS=1 WHR_TMU=1 WHR_DIRECT=1 WHR_SKIP_SWIZZLE=1 ./check --disc "$disc" --memcard "$i.ps2" "${state_args[@]}" --frames "$end" --widescreen "$@" --frames-dir "$i" --frame-every "$every" > "$i.log" 2>&1
    grep -E '\[audit\]|dispatches:|stopped' "$i.log"|tail -3
    if grep -E 'Validation Error|\[gpu\] error' "$i.log"; then exit 1; fi
done
grep -qF "[whr-114] direct RGBA textures enabled" on.log
grep -qF "native surface renderer enabled, no GS RAM buffer" on.log
grep -Eq 'native targets, GS bytes 0, .*unsupported 0$' on.log
grep -qF 'fallback 0, materialized 0 blocks in 0 reads' on.log
grep -qF 'dispatches: upload 0 copy_read 0 copy_write 0 load_clut 0 display 0 raster 0 resolve 0 snapshot 0 decode 0 zmerge 0' on.log
for i in off on; do
    grep -F "stopped after $end frames" "$i.log" > "$i.stop"
done
cmp off.stop on.stop
if [ "$every" = 1 ] && [ "$end" -ge 92 ]; then
    grep -F "first logo strip" on.log
    for frame in 00047 00048 00049 00050 00051 00052 00053 00054 00055 00056; do
        test -s "on/frame_$frame.ppm"
    done
    if cmp -s on/frame_00047.ppm on/frame_00055.ppm; then
        echo "Opening movie did not advance" >&2
        exit 1
    fi
fi
test "$(find off -name '*.ppm'|wc -l)" -gt 0
test "$(find off -name '*.ppm'|wc -l)" -eq "$(find on -name '*.ppm'|wc -l)"
for f in off/*.ppm; do cmp "$f" "on/$(basename "$f")"; done
echo "EE cycles and $(ls off/*.ppm|wc -l) pictures identical."
