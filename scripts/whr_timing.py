#!/usr/bin/env python3
"""Install paired WHR draw/submission hooks and the WHR_60FPS switch in locally generated WHR C++."""
import argparse
import hashlib
from pathlib import Path

ANCHOR = "L_00139438:\n"
SCHEDULE = "4cfcc1a63ea6f58495f1409525465f8b8b0d8514a720fd90589c27b674ad75b9"
HOOK = ('    { static const bool whr_60 = std::getenv("WHR_60FPS") && '
        'std::getenv("WHR_60FPS")[0] == \'1\'; if (whr_60) c.f[1] = 0x42780000u; }\n')


IDLE = "    if (c.fcr31 & kFpuCondition) ps2::kernel::whr_clock_wait(c);\n"
RANGES = (
    ("unit_0053.cpp", "L_0024D6A0:", "L_0024D920:", "2d471eb0f4f27499602b5480f1d03286e7d728712809a7659a75e225042dec49"),
    ("unit_0044.cpp", "L_002105D0:", "L_00210610:", "0a3c8ca4c4e6e3bbd3d434f7993f0e692bc18d1a3d59b4eab67234e653888b87"),
)


def check_timer(folder):
    for filename, begin, end, expected in RANGES:
        content = (folder/filename).read_text()
        a = content.index(begin)
        if end in content[a:]:
            b = content.index(end, a)
        elif filename == "unit_0053.cpp":
            b = content.index("\n}", content.index("L_0024D8E4:", a))+2
        else:
            raise ValueError("Missing timer boundary")
        if hashlib.sha256(content[a:b].encode()).hexdigest() != expected:
            raise ValueError("Unknown wait implementation. No changes made.")


HEADER = '#include "ps2/whr_rate.hpp"\n'
DRAW = '    if (whr_rate::skip(c.r[16].w[0], ld32(c.r[16].w[0] + 112u))) goto L_00139674;\n'
HOLD = '    if (whr_rate::hold(c.r[16].w[0], ld32(c.r[16].w[0] + 112u))) goto L_00139508;\n'


def region(lines, first, last, expected):
    if lines.count(first) != 1 or lines.count(last) != 1:
        raise ValueError("Missing or ambiguous draw labels")
    start, end = lines.index(first), lines.index(last)
    if hashlib.sha256("".join(lines[start:end]).encode()).hexdigest() != expected:
        raise ValueError("Unsupported WHR draw path. No changes made.")
    return start, end


def instrument(source):
    lines = source.splitlines(keepends=True)
    if IDLE in lines:
        lines.remove(IDLE)
    if HEADER in lines:
        if not all(lines.count(x) == 1 for x in (HEADER, DRAW, HOLD)):
            raise ValueError("Incomplete WHR render hook")
        for x in (HEADER, DRAW, HOLD):
            lines.remove(x)
    if any("whr_rate::" in s for s in lines):
        raise ValueError("Unexpected WHR render hook")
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
    submit, _ = region(lines, "L_001394FC:\n", "L_00139508:\n",
                       "90f579cc31642132c9fd5742f7f4dfce13d2f0bfb9800c5cfe7189270f2e319f")
    start, _ = region(lines, "L_001395AC:\n", "L_0013967C:\n",
                      "e4909d56777eeeb24f0c320bb4f4e3ccef5ae3dd816c1cb3e9f540a979a1240d")
    # Keep the exit and scene change paths intact. Pair a skipped list with
    # exactly one suppressed clear/submit at the next iteration.
    draw = lines.index("L_001395C8:\n", start) - 2
    lines.insert(draw, DRAW)
    lines.insert(submit + 2, HOLD)
    region(lines, "L_00139410:\n", "L_00139470:\n",
           "da03655a933a1e6b9964b8329a1eb7c8e211147b53be43d7404f42d6a16622fd")
    branch = lines.index("    c.budget -= 6;\n", index) + 1
    if "kFpuCondition" not in lines[branch]:
        raise ValueError("Missing wait loop branch")
    lines.insert(branch, IDLE)
    lines.insert(0, HEADER)
    return "".join(lines)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folder", type=Path, nargs="?", default=Path("generated/WHR-ARM"))
    args = ap.parse_args()
    candidates = [p for p in args.folder.glob("unit_*.cpp") if ANCHOR in p.read_text()]
    if len(candidates) != 1:
        ap.error("Expected a single WHR timing unit")
    unit, = candidates
    check_timer(args.folder)
    before = unit.read_text()
    after = instrument(before)
    if after != before:
        unit.write_text(after)
    print(f"{unit}: WHR_GAME_RATE and WHR_IDLE_WAIT installed")
