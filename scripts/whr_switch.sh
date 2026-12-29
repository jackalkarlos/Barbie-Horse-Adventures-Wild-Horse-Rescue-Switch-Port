#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
mode=${1:-OFF}
build=${WHR_SWITCH_BUILD:-build/switch-WHR}
generated=${WHR_GENERATED:-"$PWD/generated/WHR-ARM"}
elf=${WHR_ELF:-games/WHR/disc/SLUS_206.64}
extra=()
case "$mode" in
    GENERATE) build=build/whr-train; extra+=("-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG") ;;
    USE)
        build=build/whr-use
        # Recompile on a new recording even with an existing Ninja cache.
        profiles=(build/whr-profiles/CMakeFiles#*.gcda)
        test -f "${profiles[0]}" || { echo "Run scripts/whr_profiles.py first" >&2; exit 2; }
        stamp=$(sha256sum "${profiles[@]}" | sha256sum | cut -c1-16)
        extra+=("-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG -DPS2_WHR_PROFILE_ID=0x${stamp}ULL" "-DPS2_PGO_DIR=$PWD/build/whr-profiles")
        ;;
    OFF) ;;
    *) echo "usage: bash scripts/whr_switch.sh OFF|GENERATE|USE"; exit 2 ;;
esac
python3 scripts/whr_timing.py "$generated"
python3 scripts/whr_static.py --ensure --dest "$generated" --elf "$elf"
python3 scripts/whr_vu.py "$generated"
python3 scripts/whr_terrain.py "$generated"
cmake -G Ninja -S . -B "$build" \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DPS2_SWITCH_PGO="$mode" -DPS2_SWITCH_LTO=OFF -DPS2_GAME_OPT=-O3 \
    -DPS2_VULKAN=ON -DNVK_SDK="$PWD/tools/nvk-sdk/portlibs/switch" \
    -DSWITCH_TITLE="Wild Horse Rescue - Native" -DSWITCH_AUTHOR="WHR / ps22switch" \
    -DSWITCH_VERSION=0.11.6 -DPS2_SWITCH_GPU_BACKEND=dk3d \
    -DPS2_GENERATED="$generated" "${extra[@]}"
ninja -C "$build" -j"${JOBS:-4}" ps2run_nro
