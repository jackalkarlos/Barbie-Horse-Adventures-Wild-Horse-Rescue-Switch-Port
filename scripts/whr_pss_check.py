#!/usr/bin/env python3
"""Compare native PSS scanout with the software renderer for three WHR states."""
import argparse
import hashlib
from pathlib import Path
import re

# (disc stem, number of 5-tick samples, final tick, decoded pictures, final tick of long run)
CASES = {"sintro": ("SINTRO_N", 57, 1560, 625, 2790),
         "bstory": ("BINTRO_N", 64, 3780, 2722, 9315),
         "attr":   ("ATTR_N", 41, 4740, 722, 6165)}
PSS = b"P6\n640 480\n255\n"
MENU = b"P6\n640 448\n255\n"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def check_run(root, name, stem, tick, software=False):
    prefix = "full-" if software else ""
    log = (root / (prefix + name + ".log")).read_text(errors="replace")
    require(stem + ".PSS" in log, f"{name}: file was not opened")
    stop = re.search(r"stopped after (\d+) frames, (\d+) cycles: frame limit reached", log)
    require(stop and int(stop[1]) == tick, f"{name}: did not reach {tick}")
    if not software:
        for flag in ("via whr_pss", "native targets, GS bytes 0", "unsupported 0",
                     "fallback 0", "draws requiring unavailable bands 0"):
            require(flag in log, f"{name}: missing {flag}")
        for flag in ("Validation Error", "[gpu] error"):
            require(flag not in log, f"{name}: {flag}")
    return stop[2], log


def pictures(root, name):
    for f in sorted((root / name).glob("frame_*.ppm")):
        pixels = f.read_bytes()
        if pixels.startswith(PSS):
            require(len(pixels) == len(PSS) + 640*480*3, f"{f}: truncated movie")
            yield f.name, pixels
        else:
            require(pixels.startswith(MENU) and len(pixels) == len(MENU) + 640*448*3,
                    f"{f}: unexpected scanout")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("reference", type=Path)
    p.add_argument("native", type=Path)
    p.add_argument("--through", type=Path, help="additional complete playback runs")
    p.add_argument("--output", type=Path, help="write SHA-256 sums for matched PPM files")
    a = p.parse_args()
    sums = []
    for name, (stem, expected, end, length, last) in CASES.items():
        cycles, _ = check_run(a.reference, name, stem, end, True)
        got, _ = check_run(a.native, name, stem, end)
        require(got == cycles, f"{stem}: EE cycle mismatch")
        seq = []
        hashes = set()
        for fn, pixels in pictures(a.reference, name):
            require((a.native / name / fn).read_bytes() == pixels, f"{stem}: mismatch {fn}")
            digest = hashlib.sha256(pixels).hexdigest()
            sums.append(f"{digest}  {name}/{fn}\n")
            hashes.add(digest)
            seq.append(fn)
        require(len(seq) == expected and len(hashes) >= 5, f"{stem}: missing or frozen video")
        require(seq == [fn for fn, _ in pictures(a.native, name)], f"{stem}: scanout timing")
        print(f"{stem} {len(seq)}/{expected} exact, {len(hashes)} distinct, {cycles} EE cycles")
        if a.through:
            _, log = check_run(a.through, name, stem, last)
            expected_line = f"PSS {(length+2)*1200} tiles in {length+1} batches, {length} full frames"
            require(expected_line in log, f"{stem}: incomplete movie")
            movie = list(fn for fn, _ in pictures(a.through, name))
            require(len(movie) >= length*2//15 - 1, f"{stem}: too few movie samples")
            final = a.through / name / f"frame_{last:05d}.ppm"
            require(final.read_bytes().startswith(MENU), f"{stem}: missing return to game")
            print(f"{stem} {length} frames, {len(movie)} samples, {movie[0]}..{movie[-1]}, exit OK")
    if a.output:
        a.output.write_text("".join(sums))


if __name__ == "__main__":
    main()
