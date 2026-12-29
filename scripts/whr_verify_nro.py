#!/usr/bin/env python3
"""Check a local WHR Switch build against its generated VU table and linked ELF."""
from pathlib import Path
import hashlib
import os
import re
import struct
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
build = root / os.environ.get("WHR_SWITCH_BUILD", "build/switch-WHR")
generated = root / os.environ.get("WHR_GENERATED", "generated/WHR-ARM")
nro = Path(sys.argv[1]) if len(sys.argv) > 1 else build / "ps2run.nro"
blob = nro.read_bytes()
assert blob[16:20] == b"NRO0"
end, = struct.unpack_from("<I",blob,24)
assert blob[end:end+4] == b"ASET"
at,size = struct.unpack_from("<QQ",blob,end+24)
assert at and size == 0x4000 and end+at+size <= len(blob)
nacp = blob[end+at:end+at+size]
assert nacp == (build / "ps2run.nacp").read_bytes()
assert nacp.split(b"\0",1)[0] == b"Wild Horse Rescue - Native"
assert nacp[0x3060:0x3070].split(b"\0",1)[0] == b"0.11.6"
assert b"WHR_NATIVE_GS" in blob and b"[whr-116] direct RGBA textures enabled" in blob
assert b"WHR_TMU_GROUP" in blob
assert b"WHR_GAME_RATE" in blob and b"WHR_SPEED_LOG" in blob
assert b"updates draws next_target speed" in blob
from whr_timing import instrument, check_timer
check_timer(generated)
assert b"WHR_IDLE_WAIT" in blob and b"idle_polls queue_ms" in blob
unit = (generated / "unit_000E.cpp").read_text()
assert instrument(unit) == unit
assert b"WHR_FORMAT_NEW_CARD" in blob and b"new, formatted 8 MiB" in blob
assert b"WHR_SURFACES" in blob and b"whr_surface" in blob and b"whr_movie" in blob
assert b"first logo strip" in blob and b"whr_pss" in blob and b"first PSS tiles" in blob
assert b"[whr-116] native surface renderer enabled, no GS RAM buffer" in blob
nm = Path(os.environ["DEVKITPRO"]) / "devkitA64/bin/aarch64-none-elf-nm"
symbols = subprocess.check_output([nm,"-SC",build/"ps2run.elf"],text=True)
assert "whr_clock_wait" in symbols
match = re.search(r"^([0-9a-f]+) ([0-9a-f]+) \w gen::kVuPrograms$",symbols,re.M)
addr,amount = (int(n,16) for n in match.groups())
methods = {key:int(a,16) for a,key in re.findall(r"^([0-9a-f]+) [0-9a-f]+ [tT] .*?::vu1_([A-F0-9]{16})\(",symbols,re.M)}
raw = (generated/"vu1_table.cpp").read_text().split("Program kVuPrograms[] = {")[1].split("};")[0]
entries = re.findall(r"\{0x([0-9A-F]{16})ull, [^,]+, (\d+)\}",raw)
assert amount == len(entries)*24 and len(entries) >= 700
seen = set()
for i,(key,mode) in enumerate(entries):
    uid,ptr,m = struct.unpack_from("<QQi4x",blob,addr+24*i)
    assert int(key,16) == uid and key not in seen and m == int(mode), (key,uid,m)
    assert ptr and methods[key] == ptr,(key,methods.get(key),ptr)
    seen.add(key)
expected = set((root/"scripts/whr_vu_static.keys").read_text().split())
assert len(expected) == 700 and expected <= seen
assert {"E117E9CBE48BE337", "30D42FC54827A5A0"} <= seen
from whr_terrain import KEY, MARKER, section
source, = (p for p in generated.glob("*vu1_*.cpp") if "void vu1_"+KEY+"_b(" in p.read_text())
assert MARKER in section(source.read_text())
commands = subprocess.check_output(["ninja","-C",build,"-t","commands","ps2run_nro"],text=True)
flags = [re.findall(r"(?:^|\s)(-O\S*)",x) for x in commands.splitlines() if " -c " in x and "aarch64-none-elf-" in x]
assert flags and all(f and f[-1]=="-O3" for f in flags), [x for x in flags if not x or x[-1]!="-O3"][:10]
print("NRO0 ASET NACP 0.11.6 OK",len(blob),"bytes")
print("Verified",len(seen),"VU keys, flags and function addresses,",len(flags),"compile commands -O3")
print(hashlib.sha256(blob).hexdigest(),nro.name)
