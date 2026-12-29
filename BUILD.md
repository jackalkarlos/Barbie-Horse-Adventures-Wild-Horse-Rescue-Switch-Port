Building the Switch port
========================

Check your disc first
---------------------

Use a raw Mode 2 BIN of the US PS2 release, `SLUS_206.64`. It has 295,619
sectors of 2,352 bytes each. An extracted ISO or a CUE file won't work.
The filename on your PC doesn't matter.

From the project folder, run this with Python 3. Replace the path inside
the quotes with the path to your own BIN.

```sh
python3 build.py --check "/path/to/your game.bin"
```

On Windows you can use `py build.py --check "D:\Games\disc.bin"` in PowerShell.
The check only reads the file. You can also compare the SHA-256 with
`(Get-FileHash "D:\Games\disc.bin" -Algorithm SHA256).Hash`.

| File | Expected value |
| --- | --- |
| Size | 695,295,888 bytes |
| SHA-256 | `f34d42c1a61e654c312e61358c3c7019e9942790ab9d1570d8289a778425c481` |

Get the tools
-------------

Use Linux for the build. On Windows, you can use a Linux environment in WSL2.
Keep the project in your Linux home directory and use a path like
`/mnt/d/Games/disc.bin` for the BIN.

1. Install Git, Python 3, Bash, CMake 3.20 or newer, Ninja, Clang 19, libc++ and libc++abi.
2. Install [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the Switch development tools, including devkitA64, libnx, deko3d, Switch tools, SDL2 and Mesa. The stock deko3d build uses devkitPro's portlibs.
3. Open a new terminal. Check that `echo "$DEVKITPRO"` points to your installation, usually `/opt/devkitpro`.

If you already downloaded the source, open its folder. Otherwise run

```sh
git clone https://github.com/jackalkarlos/Barbie-Horse-Adventures-Wild-Horse-Rescue-Switch-Port.git
cd Barbie-Horse-Adventures-Wild-Horse-Rescue-Switch-Port
```

Build
-----

```sh
python3 build.py "/path/to/your game.bin"
```

The script verifies the disc, builds the PC tools, boots the game briefly
with a temporary memory card, prepares all ten IOP modules and 700 static
VU1 programs, then builds and checks the NRO. No manual gameplay captures
are needed. The first compile can take a while. If you run out of memory,
try the same command with `-j 1`.

Install
-------

1. Copy the `switch` folder from `dist` to the root of your SD card.
2. Put a **copy** of the verified BIN in `switch/whr-native` and name it `disc.bin`.
3. Start the port from the Homebrew Menu in full memory mode.

```text
switch/whr-native/
    whr-native.nro
    launch.txt
    disc.bin
```

Updating an existing installation? Back up your saves and replace only
`whr-native.nro` and `launch.txt`. Keep `WHR.ps2` and `WHR.backups`.

The script keeps local intermediate files under `build/whr`. To stop before
the Switch step, run `python3 build.py --prepare "/path/to/your game.bin"`.
If the first boot fails, look in `build/whr/first-boot.log`.
Keep your disc, generated code, NRO and saves private.
