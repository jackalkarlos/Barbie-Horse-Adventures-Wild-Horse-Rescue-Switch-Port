#!/usr/bin/env python3
"""Read WHR_SPEED_LOG windows on a PC. Speed measures NTSC time, not rendered FPS."""
import argparse
from pathlib import Path
import math

FIELDS = "frame fields wall_ms wait_ms shapes updates draws next_target speed".split()


def read(path):
    rows = []
    with path.open(encoding="utf-8-sig") as f:
        header = next(f, "").split()
        if header not in (FIELDS, FIELDS + ["idle_polls", "queue_ms"]):
            raise ValueError("hiz-115.txt veya hiz-116.txt dosyası bekleniyor.")
        for line in f:
            try:
                row = [float(x) for x in line.split()]
            except ValueError:
                continue
            if len(row) != len(header) or not all(math.isfinite(x) and x >= 0 for x in row):
                continue
            if row[1] > 0 and row[2] > 0 and row[5] >= row[6]:
                rows.append(row)
    return rows


def speed(row):
    return row[1] * 1001 / 60 / row[2]


def summary(rows):
    total = [sum(col) for col in zip(*rows)]
    return (f"{speed(total):.2f}x  •  {total[5]*1000/total[2]:.1f} güncelleme/sn  •  "
            f"{total[6]*1000/total[2]:.1f} çizim/sn  •  {total[2]/1000:.1f} sn")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("file", type=Path)
    ap.add_argument("--start", type=int, default=0)
    ap.add_argument("--end", type=int, default=2**63)
    args = ap.parse_args()
    try:
        rows = [r for r in read(args.file) if args.start <= r[0] <= args.end]
    except (OSError, ValueError) as e:
        ap.error(str(e))
    if not rows:
        ap.error("Seçilen aralıkta ölçüm yok.")
    print("Tüm aralıklar  ", summary(rows))
    heavy = [r for r in rows if r[6] and r[4] >= 4800*r[6]]
    if heavy:
        print("Yoğun sahneler ", summary(heavy))
    if len(rows[0]) == 11:
        for label, group in [("Genel", rows), ("Yoğun", heavy)]:
            if group:
                polls = sum(r[9] for r in group)
                queue = sum(r[10] for r in group)
                elapsed = sum(r[2] for r in group)
                print(f"{label}  •  {int(polls):,} atlanan saat sorgusu  •  "
                      f"kare gönderiminde geçen süre {queue/1000:.2f} sn (%{100*queue/elapsed:.1f})")
    print("En yavaş aralıklar")
    for r in sorted(heavy or rows, key=speed)[:5]:
        print(f"{int(r[0]-r[1])}–{int(r[0])}   {summary([r])}")
    print("1.00x tam hızdır. Çizim sayısı oyunun hazırladığı sahneleri gösterir.")


if __name__ == "__main__":
    main()
