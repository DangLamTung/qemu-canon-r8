#!/usr/bin/env python3
"""Check the numeric invariants of xpan_mmu.c (presets + LiveView row geometry).

These are the rules that broke silently before, so they are asserted rather than
trusted. Two independent groups:

STILL PIPELINE (presets table)
  * h_l is a multiple of 16                     (JPEG MCU)
  * y0 == 316 + (3368 - h_l) / 2                (centred in Canon's 16:9 window)
  * m1/s1/s2 == round16(stock * h_l / 3368)

LIVEVIEW ROWS (lv_rows_main / lv_rows_alt tables)
  * win_h == even(win_w * h_l / 6000)           (same formula as the C code)
  * win_h <= area_h                             (window must fit)
  * y_area == (area_h - win_h) / 2
  * result ratio  win_w / win_h  is within 1 % of 6000 / h_l
  * stock rows of the set we do NOT touch keep Canon's values

Exit 0 = all invariants hold, 1 = violation, 2 = table not found.

    ./scripts/test_xpan_presets.py
"""
import os
import re
import sys

STOCK_H, STOCK_Y0 = 3368, 316
STOCK_M1, STOCK_S1, STOCK_S2 = 2240, 1680, 1344

# window widths present in the stock frame-row table (LCD 900/848, EVF1 1024/964)
STOCK_WIN_W = {900, 848, 1024, 964}

DEFAULT_SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           "..", "ml_build_r8_150", "modules", "xpan_mmu", "xpan_mmu.c")


def round16(x):
    return int(round(x / 16.0)) * 16


def even_up(v):
    return (v + 1) & ~1


def parse_presets(src):
    rows = []
    pat = re.compile(r'\{\s*"([^"]+)"\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}')
    for m in pat.finditer(src):
        rows.append({"name": m.group(1), "y0": int(m.group(2)), "h_l": int(m.group(3)),
                     "m1": int(m.group(4)), "s1": int(m.group(5)), "s2": int(m.group(6))})
    return rows


def parse_lv_rows(src, table):
    """Pull { addr, win_w, area_h, x_pad, y_pad, mask, stock... } for one table."""
    m = re.search(r"static const struct lv_row %s\[\] = \{(.*?)\n\};" % table, src, re.S)
    if not m:
        return []
    out = []
    row_pat = re.compile(
        r"\{\s*(0x[0-9A-Fa-f]+)u?\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,"
        r"\s*(LV_[^\s,]+(?:\|LV_[^\s,]+)*)\s*,\s*(\d+)u?\s*,\s*(\d+)u?\s*,\s*(\d+)u?\s*,\s*(\d+)u?\s*\}")
    for r in row_pat.finditer(m.group(1)):
        out.append({"addr": int(r.group(1), 16), "win_w": int(r.group(2)),
                    "area_h": int(r.group(3)), "x_pad": int(r.group(4)),
                    "y_pad": int(r.group(5)), "mask": r.group(6),
                    "stock5": int(r.group(7)), "stock7": int(r.group(8)),
                    "stock9": int(r.group(9)), "stock11": int(r.group(10))})
    return out


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_SRC
    if not os.path.exists(path):
        print(f"source not found: {path}", file=sys.stderr)
        return 2
    src = open(path, encoding="utf-8", errors="replace").read()
    presets = parse_presets(src)
    main_rows = parse_lv_rows(src, "lv_rows_main")
    alt_rows = parse_lv_rows(src, "lv_rows_alt")

    if not presets:
        print("no preset rows matched - did the table layout change?", file=sys.stderr)
        return 2
    if not main_rows or not alt_rows:
        print(f"liveview row tables not parsed (main={len(main_rows)}, alt={len(alt_rows)})",
              file=sys.stderr)
        return 2

    bad = 0
    print(f"{path}\n{len(presets)} preset(s), {len(main_rows)} main row(s), "
          f"{len(alt_rows)} alt row(s)\n")

    for r in presets:
        errs = []
        name, h = r["name"], r["h_l"]
        if name.startswith("OFF"):
            if (r["y0"], h, r["m1"], r["s1"], r["s2"]) != (STOCK_Y0, STOCK_H, STOCK_M1, STOCK_S1, STOCK_S2):
                errs.append("stock row differs from Canon 16:9 values")
        else:
            if h % 16:
                errs.append(f"h_l {h} not a multiple of 16")
            if r["y0"] != STOCK_Y0 + (STOCK_H - h) // 2:
                errs.append(f"y0 {r['y0']} != {STOCK_Y0 + (STOCK_H - h) // 2}")
            for key, stock in (("m1", STOCK_M1), ("s1", STOCK_S1), ("s2", STOCK_S2)):
                want = round16(stock * h / STOCK_H)
                if r[key] != want:
                    errs.append(f"{key} {r[key]} != {want}")

        # ---- liveview geometry for this preset, both row sets
        if not name.startswith("OFF"):
            for tag, rows in (("main", main_rows), ("alt", alt_rows)):
                for i, row in enumerate(rows):
                    # window WIDTH is Canon's stock value and must never change:
                    # these are the only widths present in the dumped table.
                    if row["win_w"] not in STOCK_WIN_W:
                        errs.append(f"{tag}[{i}] win_w {row['win_w']} is not a stock width")
                    if tag == "main":
                        raw_h = (row["win_w"] * h + 3000) // 6000
                        y_area = ((row["area_h"] - raw_h + 2) // 4) * 2
                        win_h = row["area_h"] - 2 * y_area
                        if y_area % 2 != 0:
                            errs.append(f"{tag}[{i}] y_area {y_area} is ODD (YUV 4:2:0 violation)")
                        if (row["y_pad"] + y_area) % 2 != 0:
                            errs.append(f"{tag}[{i}] y_vram {row['y_pad'] + y_area} is ODD")
                    else:
                        win_h = even_up((row["win_w"] * h + 3000) // 6000)
                        y_area = (row["area_h"] - win_h) // 2
                    if win_h > row["area_h"]:
                        errs.append(f"{tag}[{i}] win_h {win_h} > area_h {row['area_h']}")
                        continue
                    if win_h % 2:
                        errs.append(f"{tag}[{i}] win_h {win_h} odd")
                    ratio_got = row["win_w"] / win_h
                    ratio_want = 6000.0 / h
                    if abs(ratio_got - ratio_want) / ratio_want > 0.006:
                        errs.append(f"{tag}[{i}] ratio {ratio_got:.4f} vs {ratio_want:.4f}")
                    if y_area < 0:
                        errs.append(f"{tag}[{i}] negative y_area")
                    # VRAM y must stay inside the panel
                    if row["y_pad"] + y_area + win_h > 768 + 8:
                        errs.append(f"{tag}[{i}] vram overflow")

        if errs:
            bad += 1
            print(f"[FAIL] {name}")
            for e in errs:
                print(f"        {e}")
        else:
            print(f"[ ok ] {name:20s} h={h:5d} y0={r['y0']:5d} "
                  f"({len(main_rows) + len(alt_rows)} liveview row(s) sane)")

    # ---- cross-check every stock() against the dumped stock table ----------
    dump_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                             "..", "analysis", "qemu_frame_rows_dump.log")
    dump = {}
    if os.path.exists(dump_path):
        dre = re.compile(r"rows\[\s*\d+\] @0x([0-9A-Fa-f]+): ([-\d,]+)")
        for line in open(dump_path, encoding="utf-8", errors="replace"):
            m = dre.search(line)
            if m:
                words = [int(x) for x in m.group(2).split(",")]
                if len(words) == 12:
                    dump[int(m.group(1), 16)] = words
        for tag, rows in (("main", main_rows), ("alt", alt_rows)):
            for i, row in enumerate(rows):
                w = dump.get(row["addr"])
                if not w:
                    continue
                for off, key in ((5, "stock5"), (7, "stock7"), (9, "stock9"), (11, "stock11")):
                    if row[key] != w[off]:
                        bad += 1
                        print(f"[FAIL] {tag}[{i}] @0x{row['addr']:08X} {key} "
                              f"{row[key]} != dumped w{off} {w[off]}")
    else:
        print(f"note: {dump_path} missing - skipped the stock cross-check")

    # the two row sets must not overlap (a row cannot be in both)
    main_addrs = {r["addr"] for r in main_rows}
    alt_addrs = {r["addr"] for r in alt_rows}
    if main_addrs & alt_addrs:
        bad += 1
        print(f"[FAIL] a row appears in both sets: {[hex(a) for a in main_addrs & alt_addrs]}")

    print()
    if bad:
        print(f"[FAIL] test_xpan_presets.py: {bad} failure(s)")
        return 1
    print(f"[PASS] test_xpan_presets.py: {len(presets)} presets x 2 row sets OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
