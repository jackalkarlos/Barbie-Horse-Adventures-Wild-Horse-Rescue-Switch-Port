#!/usr/bin/env python3
"""Check a US Wild Horse Rescue disc and build a local Switch port."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
WORK = ROOT / "build/whr"
BOOT = WORK / "host-src"
ARM = WORK / "WHR-ARM"
ELF = WORK / "SLUS_206.64"
SIZE = 695295888
SHA256 = "f34d42c1a61e654c312e61358c3c7019e9942790ab9d1570d8289a778425c481"


def check_disc(path):
    if not path.is_file():
        raise ValueError(f"File not found: {path}. Pass the path to your US PS2 .bin file.")
    size = path.stat().st_size
    if size != SIZE:
        raise ValueError(f"Got {size:,} bytes. Expected {SIZE:,} bytes (US SLUS_206.64, "
                         "raw Mode 2, 2352 bytes per sector). An extracted ISO won't work.")
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    if h.hexdigest() != SHA256:
        raise ValueError(f"Different disc image.\nExpected SHA-256 {SHA256}\nFound    SHA-256 {h.hexdigest()}")
    print(f"Verified US SLUS_206.64, {SIZE:,} bytes\nSHA-256 {SHA256}", flush=True)


def save_changed(path, data):
    if not path.is_file() or path.read_bytes() != data:
        path.write_bytes(data)


def extract_elf(disc):
    # Only called after checking the complete BIN. Mode 2 Form 1 payload
    # starts at offset 24 in each raw sector.
    sys.path.insert(0, str(ROOT/"scripts"))
    from whr_iop import directory, u32
    from whr_static import ELF_SHA
    with disc.open("rb") as f:
        def sector(n):
            f.seek(2352*n + 24)
            return f.read(2048)
        record = directory(sector, sector(16)[156:])["SLUS_206.64"]
        start, size = u32(record, 2), u32(record, 10)
        data = b"".join(sector(start+i) for i in range((size+2047)//2048))[:size]
    if hashlib.sha256(data).hexdigest() != ELF_SHA:
        raise ValueError("The boot executable doesn't match SLUS_206.64.")
    save_changed(ELF, data)


def prerequisites(prepare):
    needed = ["bash", "cmake", "ninja", "clang++-19", "python3"]
    missing = [tool for tool in needed if not shutil.which(tool)]
    if not prepare:
        sdk = os.environ.get("DEVKITPRO")
        if not sdk:
            missing.append("DEVKITPRO (set it to your devkitPro directory)")
        else:
            for item in ("cmake/Switch.cmake", "devkitA64/bin/aarch64-none-elf-g++",
                         "libnx/lib/libnx.a", "libnx/lib/libdeko3d.a", "portlibs/switch/lib/libSDL2.a"):
                if not (Path(sdk)/item).is_file():
                    missing.append(item)
    if missing:
        raise ValueError("Missing " + ", ".join(missing) + ". See BUILD.md.")


def run(*args, **kwargs):
    subprocess.run(args, cwd=ROOT, check=True, **kwargs)


def build(disc, jobs, prepare):
    prerequisites(prepare)
    WORK.mkdir(parents=True, exist_ok=True)
    extract_elf(disc)
    cfg = ["cmake", "-G", "Ninja", "-S", ".", "-DCMAKE_BUILD_TYPE=Release",
           "-DCMAKE_CXX_COMPILER=clang++-19", "-DCMAKE_CXX_FLAGS=-stdlib=libc++", "-DPS2_VULKAN=OFF"]
    print("1/4  Building the PC tools", flush=True)
    run(*cfg, "-B", "build/tools")
    run("ninja", "-C", "build/tools", "-j", jobs, "eerecomp", "vurecomp", "ioprecomp")
    print("2/4  Preparing a local first boot", flush=True)
    BOOT.mkdir(exist_ok=True)
    entries = WORK / "entries.txt"
    save_changed(entries, b"")
    run("build/tools/eerecomp", ELF, "--entries", entries, "--out", BOOT)
    # The brief first boot only needs the interpreter for VU programs.
    with tempfile.TemporaryDirectory(dir=WORK) as empty:
        run("build/tools/vurecomp", empty, BOOT)
    run(sys.executable, "scripts/whr_timing.py", BOOT)
    run(*cfg, "-B", WORK/"host", f"-DPS2_GENERATED={BOOT}", "-DPS2_GAME_OPT=-O0")
    run("ninja", "-C", WORK/"host", "-j", jobs, "ps2run")
    print("3/4  Capturing modules and compiling the VU1 table", flush=True)
    with tempfile.TemporaryDirectory(dir=WORK) as folder:
        tmp = Path(folder)
        modules = tmp/"modules"
        log = WORK/"first-boot.log"
        env = dict(os.environ, PS2_GS="sw", PS2_CAPTURE_MODULES=str(modules))
        with log.open("wb") as out:
            run(WORK/"host/ps2run", "--disc", disc, "--memcard", tmp/"boot.ps2",
                "--frames", "360", env=env, stdout=out, stderr=out)
        if not (modules/"manifest.txt").is_file():
            raise ValueError(f"No modules captured. See {log}")
        ARM.mkdir(exist_ok=True)
        for f in BOOT.iterdir():
            if f.suffix in (".cpp", ".hpp") and not f.name.startswith("vu1_"):
                save_changed(ARM/f.name, f.read_bytes())
        run("build/tools/vurecomp", "-", ARM, "--elf", ELF)
        run(sys.executable, "scripts/whr_iop.py", disc, modules, ARM)
    run(sys.executable, "scripts/whr_static.py", "--ensure", "--elf", ELF, "--dest", ARM)
    run(sys.executable, "scripts/whr_vu.py", ARM)
    run(sys.executable, "scripts/whr_terrain.py", ARM)
    if prepare:
        print("Local sources ready in", ARM)
        return
    print("4/4  Building and verifying the Switch port", flush=True)
    env = dict(os.environ, WHR_GENERATED=str(ARM), WHR_SWITCH_BUILD=str(WORK/"switch"),
               WHR_ELF=str(ELF), JOBS=jobs)
    run("bash", "scripts/whr_switch.sh", "OFF", env=env)
    run(sys.executable, "scripts/whr_verify_nro.py", env=env)
    output = ROOT/"dist/switch/whr-native"
    output.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(WORK/"switch/ps2run.nro", output/"whr-native.nro")
    shutil.copyfile(ROOT/"config/launch.txt", output/"launch.txt")
    print(f"Ready: {output}\nCopy both files to /switch/whr-native/ on your SD card.")
    print("Place a copy of the verified BIN beside them as disc.bin. Keep your WHR.ps2 save.")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("disc", type=Path, help="your raw US PS2 BIN file")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="verify the disc only, no compiler needed")
    mode.add_argument("--prepare", action="store_true", help="stop before the Switch build")
    ap.add_argument("-j", "--jobs", type=int, default=4, help="parallel compile jobs (default 4)")
    args = ap.parse_args()
    if args.jobs < 1:
        ap.error("jobs must be positive")
    disc = args.disc.resolve()
    try:
        check_disc(disc)
        if not args.check:
            build(disc, str(args.jobs), args.prepare)
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        ap.exit(1, f"Build stopped. {exc}\n")


if __name__ == "__main__":
    main()
