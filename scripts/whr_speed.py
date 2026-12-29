#!/usr/bin/env python3
"""Summarize Switch PS2_FRAME_LOG data. Rates are emulation ticks, not display FPS."""
import argparse
import math
from pathlib import Path

FIELDS = "frame wall_ms cpu_ms wait_window_ms wait_sound_ms shapes interpreted audio_ms".split()


def read_log(path):
    valid, ignored = [], 0
    with path.open(encoding="utf-8-sig", errors="replace") as f:
        if next(f, "").split() != FIELDS:
            raise SystemExit("Kare günlüğü başlığı tanınmadı.")
        for line in f:
            try:
                row = [float(x) for x in line.split()]
                if (len(row) != len(FIELDS) or not all(map(math.isfinite, row))
                        or row[1] <= 0 or not row[0].is_integer()):
                    raise ValueError
            except ValueError:
                ignored += 1
                continue
            valid.append(row)
    return valid, ignored


def report(rows):
    cols = list(zip(*rows))
    n = len(rows)
    wall = sorted(cols[1])
    p95 = wall[math.ceil(n * .95) - 1]
    rate = n * 1000 / sum(wall)
    return (f"{int(rows[0][0])}–{int(rows[-1][0])}  {rate:.1f} adım/sn  {rate*1001/60000:.2f}x  "
            f"p95 {p95:.1f} ms  pencere {sum(cols[3])/n:.1f} ms  "
            f"ses {sum(cols[4])/n:.1f} ms  şekil {sum(cols[5])/n:.0f}  "
            f"VU1 yorumlayıcı {sum(cols[6]):.0f}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("file", type=Path)
    ap.add_argument("--start", type=int, default=0)
    ap.add_argument("--end", type=int, default=2**63)
    ap.add_argument("--ticks", type=int, default=60)
    a = ap.parse_args()
    if a.ticks < 1:
        ap.error("--ticks pozitif olmalı")
    rows, bad = read_log(a.file)
    rows = [r for r in rows if a.start <= r[0] <= a.end]
    if not rows:
        ap.error("Seçilen aralıkta geçerli satır bulunamadı.")
    print(f"{len(rows)} ölçüm, dosyada {bad} bozuk satır")
    print(report(rows))
    print("En yavaş tam aralıklar")
    groups = []
    current = []
    for row in rows:
        if current and current[-1][0]+1 != row[0]:
            current = []
        current.append(row)
        if len(current) == a.ticks:
            groups.append(current)
            current = []
    for seq in sorted(groups, key=lambda g: -sum(r[1] for r in g))[:5]:
        print(report(seq))
    print("1.00x yaklaşık 59,94 NTSC adımı/sn demektir. Pencere ve ses beklemeleri adım başına ortalamadır.")
    print("VU1 sayısı aralık toplamıdır. Menü ve yükleme süreleri ölçüme dahildir.")


if __name__ == "__main__":
    main()
