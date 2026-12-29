Building Wild Horse Rescue
==========================

You'll need a dump of your own US PS2 disc (`SLUS_206.64`, Mode 2).
The game files, generated C++ and SDKs stay outside the repo.

Tools
-----

On Linux, install CMake, Ninja, Python 3, Clang 19 and libc++.
See [setup.sh](scripts/setup.sh) for platform dependencies.
You can build the recompilers and run the basic tests without a disc.

```sh
cmake -S . -B build/tools -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=clang++-19 -DCMAKE_CXX_FLAGS=-stdlib=libc++ -DPS2_VULKAN=OFF
ninja -C build/tools eerecomp vurecomp ioprecomp
python3 scripts/whr_packets_test.py
clang++-19 -std=c++20 -stdlib=libc++ -Iruntime/include tests/whr_rate.cpp -o build/rate-test
./build/rate-test
```

Game files
----------

Run `bash scripts/port.sh WHR /path/to/disc.bin --native-only`.
On the first build, copy `generated/WHR` to `generated/WHR-ARM`.
Keep any existing Switch changes if you've done this before.

Run `python3 scripts/whr_static.py --ensure` to generate the static VU1 table.
Import any extra VU1 captures with `python3 scripts/whr_vu_import.py /path/to/vu1`,
then run `python3 scripts/whr_vu.py generated/WHR-ARM`.

For the ten IOP modules, use the local captures from a run with
`PS2_CAPTURE_MODULES` enabled.

```sh
python3 scripts/whr_iop.py /path/to/disc.bin /path/to/capture generated/WHR-ARM
```

Switch
------

Install devkitPro, devkitA64, libnx and deko3d. Set `DEVKITPRO` and check
the SDK paths in [whr_switch.sh](scripts/whr_switch.sh).

```sh
JOBS=4 bash scripts/whr_switch.sh OFF
python3 scripts/whr_verify_nro.py
```

The output is `build/switch-WHR/ps2run.nro`. The verifier expects the
0.11.6 set of 700 static VU1 programs and two local captures. If your
captures differ, the verification step may fail.
