#!/usr/bin/env python3
"""Analyse ML/LOGS/CRAW_TEST.LOG from a C-RAW recording experiment.

The log is written by mlv_lite at the end of every clip recorded in one of the
C-RAW formats (10-bit CRX / 12-bit CRX). It contains one line per encoded frame
plus the geometry and the encoder-manager state, which is everything needed to
decide whether Canon's encoder is doing real lossless CR2/CR3 compression.

  ./scripts/analyze_craw_test.py ML/LOGS/CRAW_TEST.LOG
  ./scripts/analyze_craw_test.py --json ML/LOGS/CRAW_TEST.LOG

Exit code: 0 = PASS, 1 = FAIL (a decision can be made), 2 = log unusable.
"""

import argparse
import json
import re
import sys


def parse(path):
    geo = {}
    frames = []
    ver = None
    with open(path, "r", errors="replace") as fh:
        for raw in fh:
            line = raw.strip()
            if not line:
                continue
            if line.startswith("CRAW_TEST"):
                parts = line.split()
                if len(parts) > 1 and parts[1].isdigit():
                    ver = int(parts[1])
            elif line.startswith("geometry"):
                for k, v in re.findall(r"(\w+)=(\S+)", line):
                    try:
                        geo[k] = int(v, 0)
                    except ValueError:
                        geo[k] = v
            elif line.startswith("frames_logged"):
                geo["frames_logged"] = int(line.split()[1])
            elif line.startswith("frame "):
                m = re.match(
                    r"frame (\d+) rc=(-?\d+) ms=(\d+) hs=(\d+) n=(\d+) "
                    r"chunk=(\d+),(\d+),(\d+) total=(\d+)", line)
                if m:
                    frames.append({
                        "i": int(m.group(1)),
                        "rc": int(m.group(2)),
                        "ms": int(m.group(3)),
                        "hs": int(m.group(4)),
                        "n": int(m.group(5)),
                        "chunk": [int(m.group(6)), int(m.group(7)), int(m.group(8))],
                        "total": int(m.group(9)),
                    })
    return ver, geo, frames


def verdict(geo, frames):
    """Return (exit_code, list of (check, ok, detail))."""
    checks = []

    def add(name, ok, detail):
        checks.append((name, ok, detail))

    if not frames:
        add("any frame logged", False, "no 'frame' lines - the encoder never completed")
        return 1, checks

    w = geo.get("w", 0)
    h = geo.get("h", 0)
    bpp = geo.get("bpp", 0)
    line = geo.get("line", 0)

    add("geometry sane", bool(w and h and bpp and line),
        "w=%s h=%s bpp=%s line=%s" % (w, h, bpp, line))

    ok_frames = [f for f in frames if f["rc"] == 0]
    add("encoder accepted every frame", len(ok_frames) == len(frames),
        "%d/%d frames rc=0" % (len(ok_frames), len(frames)))

    if not ok_frames:
        return 1, checks

    ms = [f["ms"] for f in ok_frames]
    mean_ms = sum(ms) / len(ms)
    add("encode latency < 1000 ms", max(ms) < 1000,
        "min=%d mean=%.1f max=%d ms" % (min(ms), mean_ms, max(ms)))

    hs = [f["hs"] for f in ok_frames]
    add("main header non-empty", min(hs) > 0,
        "hs min=%d max=%d" % (min(hs), max(hs)))

    ns = sorted({f["n"] for f in ok_frames})
    add("chunk count plausible (1..8)", all(1 <= n <= 8 for n in ns),
        "n values: %s" % ns)

    # The decision: Canon's lossless CR3 runs at 2.6-3.9 bits/px (EOS R fork).
    if w and h:
        totals = [f["total"] for f in ok_frames]
        mean_total = sum(totals) / len(totals)
        bits100 = int(mean_total * 8 * 100 / (w * h))
        bits = bits100 / 100.0
        add("bits/px in lossless range 2.0..4.0", 2.0 <= bits <= 4.0,
            "%.2f bits/px (mean frame %d bytes)" % (bits, mean_total))
        raw = w * h * bpp / 8.0
        add("frame smaller than raw", mean_total < raw,
            "%d bytes vs %.0f raw (%.0f%%)" % (mean_total, raw, 100.0 * mean_total / raw))

        # card throughput hint: worst case is the largest frame at 30 fps
        worst = max(totals)
        add("throughput at 30 fps plausible", worst * 30 < 400 * 1024 * 1024,
            "%.1f MB/s at 30 fps" % (worst * 30 / (1024 * 1024)))

    return (0 if all(c[1] for c in checks) else 1), checks


SELFTEST_PASS = """CRAW_TEST 2
geometry w=3840 h=2160 bpp=14 line=6720 mgr=0x01956A88 flag_old=1
frames_logged 2
frame 0 rc=0 ms=41 hs=448 n=2 chunk=2471040,639360,0 total=3110848
frame 1 rc=0 ms=39 hs=448 n=2 chunk=2470012,639288,0 total=3109748
"""

SELFTEST_WIDE = """CRAW_TEST 2
geometry w=3840 h=2160 bpp=14 line=6720 mgr=0x01956A88 flag_old=1
frames_logged 1
frame 0 rc=0 ms=55 hs=448 n=1 chunk=7257600,0,0 total=7258240
"""

SELFTEST_EMPTY = """CRAW_TEST 2
geometry w=3840 h=2160 bpp=14 line=6720 mgr=0x01956A88 flag_old=1
frames_logged 0
"""


def selftest():
    import tempfile, os
    cases = [
        ("lossless 3.0 bits/px", SELFTEST_PASS, 0),
        ("14-bit-ish 7.0 bits/px must fail", SELFTEST_WIDE, 1),
        ("no frames must fail", SELFTEST_EMPTY, 1),
    ]
    bad = 0
    for name, text, want in cases:
        fd, path = tempfile.mkstemp(suffix=".log")
        os.write(fd, text.encode())
        os.close(fd)
        try:
            ver, geo, frames = parse(path)
            got, _checks = verdict(geo, frames)
        finally:
            os.unlink(path)
        if ver != 2 or got != want:
            print("FAIL %s: got exit %d want %d (ver=%s)" % (name, got, want, ver))
            bad += 1
        else:
            print("ok   %s -> exit %d" % (name, got))
    print("selftest: %d/%d" % (len(cases) - bad, len(cases)))
    return 0 if bad == 0 else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log", nargs="?")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()
    if not args.log:
        ap.error("need a log path (or --selftest)")

    try:
        ver, geo, frames = parse(args.log)
    except OSError as exc:
        print("cannot read %s: %s" % (args.log, exc), file=sys.stderr)
        return 2

    if ver is None:
        print("%s: no CRAW_TEST header - not a C-RAW experiment log" % args.log,
              file=sys.stderr)
        return 2

    code, checks = verdict(geo, frames)
    if args.json:
        print(json.dumps({"log_version": ver, "geometry": geo,
                          "frames": len(frames), "pass": code == 0,
                          "checks": [{"check": c, "ok": o, "detail": d}
                                     for c, o, d in checks]}, indent=2))
        return code

    print("C-RAW experiment log v%d: %s" % (ver, args.log))
    print("geometry: %sx%s @ %s bpp, line %s, manager 0x%08X flag_old=%s" % (
        geo.get("w"), geo.get("h"), geo.get("bpp"), geo.get("line"),
        geo.get("mgr", 0) or 0, geo.get("flag_old")))
    print("frames: %d" % len(frames))
    ok_frames = [f for f in frames if f["rc"] == 0]
    if ok_frames:
        hs = [f["hs"] for f in ok_frames]
        ms = [f["ms"] for f in ok_frames]
        tot = [f["total"] for f in ok_frames]
        print("  hs      : %d..%d" % (min(hs), max(hs)))
        print("  chunks  : %s" % sorted({f["n"] for f in ok_frames}))
        print("  each total: %d..%d bytes" % (min(tot), max(tot)))
        print("  latency : %d..%d ms" % (min(ms), max(ms)))
    print()
    for name, ok, detail in checks:
        print("  [%s] %-38s %s" % ("PASS" if ok else "FAIL", name, detail))
    print()
    print("RESULT: %s" % ("PASS - encoder is producing real lossless data"
                          if code == 0 else "FAIL - see the checks above"))
    return code


if __name__ == "__main__":
    sys.exit(main())
