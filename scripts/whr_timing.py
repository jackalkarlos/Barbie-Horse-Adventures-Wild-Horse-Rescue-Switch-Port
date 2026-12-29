#!/usr/bin/env python3
"""Enable the optional WHR_60FPS switch in locally generated WHR C++."""
import argparse
import hashlib
from pathlib import Path

ANCHOR = "L_00139438:\n"
SCHEDULE = "4cfcc1a63ea6f58495f1409525465f8b8b0d8514a720fd90589c27b674ad75b9"
HOOK = ('    { static const bool whr_60 = std::getenv("WHR_60FPS") && '
        'std::getenv("WHR_60FPS")[0] == \'1\'; if (whr_60) c.f[1] = 0x42780000u; }\n')


def instrument(source):
    lines = source.splitlines(keepends=True)
    if lines.count(ANCHOR) != 1:
        raise ValueError("Unexpected or missing WHR timing label")
    index = lines.index(ANCHOR)
    hooked = lines[index+2:index+3] == [HOOK]
    if hooked:
        del lines[index+2]
    schedule = "".join(lines[index:index+7])
    if hashlib.sha256(schedule.encode()).hexdigest() != SCHEDULE or "WHR_60FPS" in "".join(lines):
        raise ValueError("Unrecognized timing code. No changes made.")
    lines.insert(index+2, HOOK)
    if "#include <cstdlib>\n" not in lines:
        lines.insert(0, "#include <cstdlib>\n")
    return "".join(lines)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folder", type=Path, nargs="?", default=Path("generated/WHR-ARM"))
    args = ap.parse_args()
    candidates = [p for p in args.folder.glob("unit_*.cpp") if ANCHOR in p.read_text()]
    if len(candidates) != 1:
        ap.error("Expected a single WHR timing unit")
    unit, = candidates
    before = unit.read_text()
    after = instrument(before)
    if after != before:
        unit.write_text(after)
    print(f"{unit}: WHR_60FPS available, original timing by default")
