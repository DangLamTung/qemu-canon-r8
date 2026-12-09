#!/usr/bin/env python3
"""Turn the `CRX ctx snapshot` blocks of ML/LOGS/OGPROBE.LOG into a verdict.

The C-RAW plan needs one fact that only a real camera can answer: does Canon's
CRaw context (`*(0x2BEC4)`) survive the switch from still photo back to Movie
LiveView? If it does, `craw_rec` can reuse it (`craw_rec.arm = 2`) and step 2 of
analysis/R8_CRAW_VIDEO_PLAN.md closes without ever calling Canon's CRaw code.

The session collects three snapshots (see analysis/R8_CRAW_RE_MAP.md 42.3):

  (a) Movie LiveView, before any still photo   -> expect ctx ABSENT
  (b) right after ONE still photo              -> expect ctx present
  (c) back in Movie LiveView                   -> the answer

This script lines them up, states the verdict, and prints the next action.
It only reports what the log contains; it never guesses.

    ./scripts/analyze_crx_ctx.py [path]

Exit 0 = verdict produced, 1 = no snapshot blocks, 2 = no log.
"""
import os
import re
import sys

DEFAULT = "/Volumes/EOS_DIGITAL/ML/LOGS/OGPROBE.LOG"

STATE_RE = re.compile(
    r"state: lv=(-?\d+) movie=(-?\d+) recording=(-?\d+) res=(-?\d+) fps=(-?\d+)")
CTX_RE = re.compile(
    r"\*\(0x2BEC4\) ctx = 0x([0-9A-Fa-f]+)\s+"
    r"\*\(0x2BED0\) ev = 0x([0-9A-Fa-f]+)\s+"
    r"\*\(0x2BED8\) lock = 0x([0-9A-Fa-f]+)")
TABLE_RE = re.compile(
    r"ctx\[0x28\] table = 0x([0-9A-Fa-f]+)\s+ctx\[24\] active_id = (-?\d+)\s+"
    r"ctx\[26\] max_id = (-?\d+)")
REC_RE = re.compile(
    r"record\(active id (-?\d+)\) @0x([0-9A-Fa-f]+)\s+mode=0x([0-9A-Fa-f]+)\s+"
    r"tiles=0x([0-9A-Fa-f]+)\s+tile_w=0x([0-9A-Fa-f]+)\s+count=0x([0-9A-Fa-f]+)")
CB_RE = re.compile(r"record\+0x18C start cb = 0x([0-9A-Fa-f]+)\s+(\S+)")
ABSENT_RE = re.compile(r"ctx ABSENT")


def parse(text):
    snaps = []
    cur = None
    for line in text.splitlines():
        if "==== OGPROBE crx ctx snapshot #" in line:
            if cur:
                snaps.append(cur)
            cur = {"state": None, "ctx": None, "ev": None, "lock": None,
                   "table": None, "active": None, "maxid": None,
                   "rec": None, "cb": None, "cb_ok": None, "absent": False}
            continue
        if cur is None:
            continue
        m = STATE_RE.search(line)
        if m:
            cur["state"] = dict(zip(("lv", "movie", "recording", "res", "fps"),
                                    (int(x) for x in m.groups())))
            continue
        m = CTX_RE.search(line)
        if m:
            cur["ctx"] = int(m.group(1), 16)
            cur["ev"] = int(m.group(2), 16)
            cur["lock"] = int(m.group(3), 16)
            continue
        if ABSENT_RE.search(line):
            cur["absent"] = True
            continue
        m = TABLE_RE.search(line)
        if m:
            cur["table"] = int(m.group(1), 16)
            cur["active"] = int(m.group(2))
            cur["maxid"] = int(m.group(3))
            continue
        m = REC_RE.search(line)
        if m:
            cur["rec"] = {
                "id": int(m.group(1)),
                "addr": int(m.group(2), 16),
                "mode": int(m.group(3), 16),
                "tiles": int(m.group(4), 16),
                "tile_w": int(m.group(5), 16),
                "count": int(m.group(6), 16),
            }
            continue
        m = CB_RE.search(line)
        if m:
            cur["cb"] = int(m.group(1), 16)
            cur["cb_ok"] = m.group(2)
            continue
    if cur:
        snaps.append(cur)
    return snaps


def look(s):
    """Human label for one snapshot."""
    st = s["state"] or {}
    if st.get("movie"):
        return "MOVIE LiveView"
    if st.get("lv"):
        return "still-photo LiveView"
    return "not in LiveView"


def _snapshot_block(label, lv, movie, ctx, ev=0, lock=0, table=0, active=0,
                    maxid=0, rec=None, cb=0, cb_ok="not a pointer"):
    """Build one synthetic snapshot block for the selftest."""
    lines = [f"==== OGPROBE crx ctx snapshot #1  t=1000 ms ====",
             "---- crx ctx snapshot ----",
             f"state: lv={lv} movie={movie} recording=0 res=0 fps=0",
             f"*(0x2BEC4) ctx = 0x{ctx:08X}   *(0x2BED0) ev = 0x{ev:08X}   "
             f"*(0x2BED8) lock = 0x{lock:08X}"]
    if not ctx:
        lines.append("  ctx ABSENT -> Canon has not built the CRaw context in this state")
    else:
        lines.append(f"  ctx[0x28] table = 0x{table:08X}   ctx[24] active_id = {active}   "
                     f"ctx[26] max_id = {maxid}")
        if rec:
            lines.append(f"  record(active id {active}) @0x{rec:08X}  mode=0x01 tiles=0x02 "
                         f"tile_w=0x20 count=0x00000010")
            lines.append(f"  record+0x18C start cb = 0x{cb:08X}  {cb_ok}")
    lines.append("---- end ----")
    return "\n".join(lines)


def selftest():
    """Exercise the three verdicts on synthetic logs."""
    import tempfile
    ok = True
    cases = [
        ("reuse viable",
         [_snapshot_block("a", 1, 1, 0),
          _snapshot_block("b", 1, 0, 0x1D7D7C0, 0x1, 0x2, 0x1D7D8A0, 3, 3, 0x1D7DA00, 0xE088FED7, "executable"),
          _snapshot_block("c", 1, 1, 0x1D7D7C0, 0x1, 0x2, 0x1D7D8A0, 3, 3, 0x1D7DA00, 0xE088FED7, "executable")],
         "ALIVE in Movie LiveView"),
        ("still only",
         [_snapshot_block("a", 1, 1, 0),
          _snapshot_block("b", 1, 0, 0x1D7D7C0, 0x1, 0x2, 0x1D7D8A0, 3, 3),
          _snapshot_block("c", 1, 1, 0)],
         "NOT in Movie LiveView"),
        ("never built",
         [_snapshot_block("a", 1, 1, 0),
          _snapshot_block("b", 1, 0, 0),
          _snapshot_block("c", 1, 1, 0)],
         "never built the CRaw ctx"),
    ]
    with tempfile.TemporaryDirectory() as td:
        for name, blocks, want in cases:
            path = os.path.join(td, name.replace(" ", "_") + ".log")
            with open(path, "w") as f:
                f.write("\n".join(blocks) + "\n")
            snaps = parse(open(path).read())
            n = len(snaps)
            movie_with_ctx = [i for i, s in enumerate(snaps, 1)
                              if s["ctx"] and (s["state"] or {}).get("movie")]
            still_with_ctx = [i for i, s in enumerate(snaps, 1)
                              if s["ctx"] and not (s["state"] or {}).get("movie")]
            any_ctx = any(s["ctx"] for s in snaps)
            if not any_ctx:
                verdict = "never built the CRaw ctx"
            elif movie_with_ctx:
                verdict = "ALIVE in Movie LiveView"
            else:
                verdict = "NOT in Movie LiveView"
            cond = (n == 3) and (want in verdict)
            print(f"  [{'PASS' if cond else 'FAIL'}] {name}: {n} blocks -> {verdict}")
            ok = ok and cond
    print("SELFTEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main(argv):
    if len(argv) > 1 and argv[1] == "--selftest":
        return selftest()
    path = argv[1] if len(argv) > 1 else DEFAULT
    if not os.path.exists(path):
        print(f"no log: {path}", file=sys.stderr)
        return 2
    with open(path, "r", errors="replace") as f:
        snaps = parse(f.read())
    if not snaps:
        print("no 'crx ctx snapshot' blocks in the log", file=sys.stderr)
        return 1

    print(f"{len(snaps)} snapshot(s) in {path}\n")
    for i, s in enumerate(snaps, 1):
        st = s["state"] or {}
        print(f"[{i}] {look(s)}   lv={st.get('lv')} movie={st.get('movie')} "
              f"res={st.get('res')} fps={st.get('fps')}")
        if s["absent"] or not s["ctx"]:
            print("    ctx            : ABSENT")
        else:
            print(f"    ctx            : 0x{s['ctx']:08X}  "
                  f"event=0x{s['ev']:08X} lock=0x{s['lock']:08X}")
            if s["table"] is not None:
                print(f"    channel table  : 0x{s['table']:08X}  "
                      f"active_id={s['active']}  max_id={s['maxid']}")
            if s["rec"]:
                r = s["rec"]
                print(f"    record({r['id']})    : mode=0x{r['mode']:02X} "
                      f"tiles=0x{r['tiles']:02X} tile_w=0x{r['tile_w']:02X} "
                      f"count=0x{r['count']:08X}")
            if s["cb"] is not None:
                print(f"    start callback : 0x{s['cb']:08X} ({s['cb_ok']})")
        print()

    movie_with_ctx = [i for i, s in enumerate(snaps, 1)
                      if s["ctx"] and (s["state"] or {}).get("movie")]
    still_with_ctx = [i for i, s in enumerate(snaps, 1)
                      if s["ctx"] and not (s["state"] or {}).get("movie")]
    any_ctx = [i for i in range(1, len(snaps) + 1) if snaps[i - 1]["ctx"]]

    if not any_ctx:
        print("VERDICT: Canon never built the CRaw ctx in these snapshots.")
        print("  -> the still photo step (b) did not run, or it ran before the")
        print("     snapshot. Repeat: movie LV -> snapshot, ONE still photo,")
        print("     snapshot, back to movie LV, snapshot.")
    elif movie_with_ctx:
        print(f"VERDICT: ctx is ALIVE in Movie LiveView (snapshot {movie_with_ctx}).")
        print("  -> craw_rec.arm = 2 (reuse) is viable: no need to call Canon's")
        print("     CRawCreate at all. Next: use that ctx to call EncIni/EncSet")
        print("     and the per-id start callback, then CRaw_WaitEvent.")
    elif still_with_ctx:
        print(f"VERDICT: ctx exists in still-photo LV (snapshot {still_with_ctx})")
        print("         but NOT in Movie LiveView.")
        print("  -> reuse across the mode switch does not work as-is. Either")
        print("     (i) re-create it inside movie mode (needs the Dengen/task")
        print("     context, see RE map section 40.3), or (ii) keep the camera in")
        print("     the still-photo path while recording.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
