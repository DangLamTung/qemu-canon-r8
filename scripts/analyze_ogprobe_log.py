#!/usr/bin/env python3
"""Turn ML/LOGS/OGPROBE.LOG into an Open Gate comparison table.

ogprobe appends one block per run, each block labelled with the shooting mode it
was taken in. This script lines the blocks up so the two questions that matter
for Open Gate become obvious:

  1. which LVCAP mode id does each shooting setting use (`*(0x107550)`)?
  2. which of the seven DRAM buffers (ctx+0x64..+0x80) changes between modes -
     i.e. which one is the CMOS/DIGIC blob that an open gate would have to edit?

It only reports what the log contains; it never guesses a buffer's meaning.

    ./scripts/analyze_ogprobe_log.py [path]

Exit 0 = a comparison was produced, 1 = not enough blocks, 2 = no log.
"""
import os
import re
import sys

DEFAULT = "/Volumes/EOS_DIGITAL/ML/LOGS/OGPROBE.LOG"


def parse(text):
    blocks = []
    cur = None
    for line in text.splitlines():
        m = re.search(r"==== OGPROBE run #(\d+)\s+t=(\d+) ms ====", line)
        if m:
            if cur:
                blocks.append(cur)
            cur = {"run": int(m.group(1)), "t": int(m.group(2)),
                   "mode": None, "video": None, "lv": None,
                   "lvcap": None, "bufs": {}, "props": {},
                   "mf": None, "col": None, "hd": None, "vd": None,
                   "win": None, "postdev": None, "orca": {},
                   "senwin": {}, "needle": {}}
            continue
        if cur is None:
            continue
        m = re.search(r"mode: movie=(\d+) shooting_mode=(\d+) custom=(\d+)", line)
        if m:
            cur["mode"] = tuple(int(g) for g in m.groups())
            continue
        m = re.search(r"video: res=(\d+) fps=(\d+) crop=(\d+) lv_movie_select=(\d+)", line)
        if m:
            cur["video"] = tuple(int(g) for g in m.groups())
            continue
        m = re.search(r"lv: dispsize=(\d+) disp_mode=(\d+)", line)
        if m:
            cur["lv"] = tuple(int(g) for g in m.groups())
            continue
        m = re.search(r"\*\(0x107550\) mode=(-?\d+) \(0x([0-9A-Fa-f]+)\)\s+\*\(0x107554\) sub=(-?\d+)",
                      line)
        if m:
            cur["lvcap"] = (int(m.group(1)), int(m.group(3)))
            continue
        m = re.search(r"buf\[(\d)\] @ctx\+0x[0-9A-Fa-f]+ = 0x([0-9A-Fa-f]+)\s+d2=(\d+) w04=(\d+) zero=(\d+) ptr=(\d+)",
                      line)
        if m:
            cur["bufs"][int(m.group(1))] = {
                "addr": int(m.group(2), 16), "d2": int(m.group(3)),
                "w04": int(m.group(4)), "zero": int(m.group(5)), "ptr": int(m.group(6))}
            continue
        m = re.search(r"0x([0-9A-Fa-f]{8}) rc=(-?\d+) ptr=0x([0-9A-Fa-f]+) len=(\d+) first=(-?\d+)",
                      line)
        if m:
            cur["props"][m.group(1).upper()] = (int(m.group(2)), int(m.group(4)),
                                                int(m.group(5)))
            continue
        # ---- R1..R5 sections (rounds 138-154) ----
        m = re.search(r"mode_id=(-?\d+) fps=(-?\d+)", line)
        if m:
            cur["mf"] = (int(m.group(1)), int(m.group(2)))
            continue
        m = re.search(r"-> COL\[mode\]=(\d+)\s+HD\(T2\)=(-?\d+) VD\(T0\)=(-?\d+)", line)
        if m:
            cur["col"] = int(m.group(1))
            cur["hd"] = int(m.group(2))
            cur["vd"] = int(m.group(3))
            continue
        m = re.search(r"-> sensor window W=(\d+) H=(\d+)", line)
        if m:
            cur["win"] = (int(m.group(1)), int(m.group(2)))
            continue
        # "[PostDev ctx]" line: "%d %d %d %d | %d %d  (handle=0x...)"
        m = re.search(r"(\d+) (-?\d+) (-?\d+) (-?\d+) \| (\d+) (\d+)\s+\(handle=", line)
        if m:
            cur["postdev"] = {"handle": int(m.group(1)), "thy": int(m.group(2)),
                              "thc": int(m.group(3)), "qpc": int(m.group(4)),
                              "chasewrh": int(m.group(5)), "mode": int(m.group(6))}
            continue
        # OrcaInSize: "blk0 s=.. a=.. b=.. n=.."
        m = re.search(r"blk(\d+) s=(-?\d+) a=(-?\d+) b=(-?\d+) n=(-?\d+)", line)
        if m:
            cur["orca"][int(m.group(1))] = tuple(int(g) for g in m.groups()[1:])
            continue
        # sensor-window table: "blk0 @0xE1034920: w1=0x.. .. (5832,4000) (5400,4000)"
        m = re.search(r"blk(\d+) @0x([0-9A-Fa-f]+):[^()]*\((\d+),(\d+)\) \((\d+),(\d+)\)", line)
        if m:
            cur["senwin"][int(m.group(1))] = (int(m.group(3)), int(m.group(4)),
                                              int(m.group(5)), int(m.group(6)))
            continue
        # RAM needle search: "needle 0x....: N hit(s)  A B C D"
        m = re.search(r"needle 0x([0-9A-Fa-f]{8}):\s+(\d+) hit\(s\)", line)
        if m:
            cur["needle"][int(m.group(1), 16)] = int(m.group(2))
            continue
    if cur:
        blocks.append(cur)
    return blocks


def label(b):
    parts = []
    if b["mode"]:
        parts.append("movie=%d shoot=%d" % (b["mode"][0], b["mode"][1]))
    if b["video"]:
        parts.append("res=%d fps=%d crop=%d" % (b["video"][0], b["video"][1], b["video"][2]))
    return " ".join(parts) or "(no mode line)"


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT
    if not os.path.exists(path):
        print(f"no log at {path} (card not mounted, or ogprobe never ran)", file=sys.stderr)
        return 2
    blocks = parse(open(path, encoding="utf-8", errors="replace").read())
    print(f"log: {path}")
    print(f"blocks: {len(blocks)}\n")
    if not blocks:
        print("no OGPROBE block found - the module never ran")
        return 1

    print("block | LVCAP mode/sub | shooting setting")
    print("------+----------------+--------------------------------")
    for i, b in enumerate(blocks):
        lv = f"{b['lvcap'][0]:3d}/{b['lvcap'][1]:2d}" if b["lvcap"] else "  ? / ?"
        print(f"  {i:3d} | {lv:14s} | {label(b)}")

    # which buffers differ between blocks?
    print("\nbuffer addresses per block (ctx+0x64..0x80):")
    for i, b in enumerate(blocks):
        if not b["bufs"]:
            print(f"  block {i}: (none - ctx not a pointer in this build/mode)")
            continue
        row = " ".join(f"[{k}]=0x{v['addr']:08X}" for k, v in sorted(b["bufs"].items()))
        print(f"  block {i}: {row}")

    diff = []
    if len(blocks) >= 2 and all(b["bufs"] for b in blocks[:2]):
        a, b2 = blocks[0]["bufs"], blocks[1]["bufs"]
        for k in sorted(set(a) | set(b2)):
            va = a.get(k, {}).get("addr")
            vb = b2.get(k, {}).get("addr")
            if va != vb:
                diff.append(k)
    print()
    if diff:
        print(f"buffers whose ADDRESS changed between block 0 and 1: {diff}")
        print("  -> these are per-mode allocations; compare their CONTENT next")
    elif len(blocks) >= 2:
        print("buffer addresses are identical between block 0 and 1")
        print("  -> same allocation reused, so compare content offsets instead")
    else:
        print("need at least 2 blocks to compare")

    # properties
    print("\nproperties seen:")
    keys = sorted({k for b in blocks for k in b["props"]})
    for k in keys:
        vals = [b["props"].get(k) for b in blocks]
        show = ", ".join("rc=%d len=%d first=%d" % v if v else "-" for v in vals)
        print(f"  0x{k}: {show}")

    # ---- Open Gate geometry: everything the patches depend on ----
    geom = [b for b in blocks if b["col"] is not None or b["mf"] or b["win"]]
    if geom:
        print("\nOPEN GATE GEOMETRY per block")
        print("  blk | mode_id fps | COL | HD  VD | OutImageSize | ChaseWrHsize")
        print("  ----+-------------+-----+-------+--------------+-------------")
        for i, b in enumerate(blocks):
            mf = b["mf"] or ("?", "?")
            col = b["col"] if b["col"] is not None else "?"
            hd = b["hd"] if b["hd"] is not None else "?"
            vd = b["vd"] if b["vd"] is not None else "?"
            win = "%dx%d" % b["win"] if b["win"] else "?"
            cw = b["postdev"]["chasewrh"] if b["postdev"] else "?"
            print(f"  {i:3d} | {str(mf[0]):>7s} {str(mf[1]):>3s} | {str(col):>3s} | "
                  f"{str(hd):>3s} {str(vd):>3s} | {win:>12s} | {str(cw):>5s}")

        # decision aid: does the movie block differ from the photo block?
        photo = next((b for b in blocks if b["video"] and b["video"][0] == 0), None)
        movie = next((b for b in blocks if b["video"] and b["video"][0] != 0), None)
        if photo and movie:
            print("\n  photo-vs-movie:")
            for key, name in (("mf", "mode_id/fps"), ("col", "COL"), ("win", "OutImageSize"),
                              ("hd", "HD"), ("vd", "VD")):
                pv, mv = photo.get(key), movie.get(key)
                mark = "  <== DIFFERS (patch target)" if pv != mv else "  (same)"
                print(f"    {name:14s}: photo={pv}  movie={mv}{mark}")

        # sensor-window table blocks that carry 3368 (16:9) for this mode
        for i, b in enumerate(blocks):
            if not b["senwin"]:
                continue
            rows = sorted({v[1] for v in b["senwin"].values()})
            print(f"\n  block {i}: sensor-window heights seen = {rows}")
            for k in sorted(b["senwin"]):
                w1w, w1h, w2w, w2h = b["senwin"][k]
                if w1h in (3368, 3378, 4000):
                    print(f"    blk{k}: w1=({w1w},{w1h}) w2=({w2w},{w2h})")
            if b["needle"]:
                nd = ", ".join("0x%08X x%d" % (k, v) for k, v in sorted(b["needle"].items()))
                print(f"    RAM needles: {nd}")

    print("\nnext step: take blocks in Photo LV 3:2, 4K 29.97p, 4K 23.98p, 4K 59.94p,")
    print("then diff the buffer CONTENT of the two blocks whose LVCAP ids are the FULL family")
    print("(53 / 55 / 56) against the photo block.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
