#!/usr/bin/env python3
"""Read ML/LOGS/XPAN_MMU.LOG and state what actually happened.

The module logs every step; this turns that into a verdict instead of leaving the
operator to eyeball numbers. It only reports what the log says - it never guesses
whether the picture on the screen changed, because that cannot be read from a log.

Formats understood (current xpan_mmu.c):
    apply[i:NAME] rc_res=R rc=0xH -> y0=.. encH=.. h2=..
    restore: y0=.. encH=.. h2=..
    lv: mode M wrote N row(s) for NAME
    lv: row 0xADDR wOFF: is X, expected Y - refused
    lv: mode 1 wrote 6 row(s) ...          (followed by the refusal line)

Exit code: 0 = the run produced a usable answer, 1 = nothing conclusive,
           2 = the log is missing or unreadable.

    ./scripts/analyze_xpan_log.py [path]
"""
import os
import re
import sys

DEFAULT_LOG = "/Volumes/EOS_DIGITAL/ML/LOGS/XPAN_MMU.LOG"

# what the applied preset should produce in a 12-word row (win_w / win_h ~ 6000/h_l)
EXPECT_ROWS = {1: 6, 2: 3}      # lv mode -> number of rows written


def parse(text):
    d = {
        "applies": [],
        "restores": [],
        "lv_writes": [],      # (mode, rows, preset name)
        "lv_refused": [],     # (addr, word offset, got, want)
        "lv_errors": [],
    }
    for line in text.splitlines():
        m = re.search(r"apply\[(\d+):([^\]]+)\] rc_res=(-?\d+) rc=0x([0-9a-fA-F]+)", line)
        if m:
            d["applies"].append((int(m.group(1)), m.group(2).strip(),
                                 int(m.group(3)), int(m.group(4), 16)))
        m = re.search(r"restore: y0=(\d+) encH=(\d+) h2=(\d+)", line)
        if m:
            d["restores"].append(tuple(int(g) for g in m.groups()))
        m = re.search(r"lv: mode (\d+) wrote (\d+) row\(s\) for (.+)$", line)
        if m:
            d["lv_writes"].append((int(m.group(1)), int(m.group(2)), m.group(3).strip()))
        m = re.search(r"lv: row 0x([0-9A-Fa-f]+) w(\d+): is (-?\d+), expected (-?\d+) - refused", line)
        if m:
            d["lv_refused"].append((m.group(1).upper(), int(m.group(2)),
                                    int(m.group(3)), int(m.group(4))))
        if line.startswith("lv: ") and "refused" not in line and "wrote" not in line:
            d["lv_errors"].append(line.strip())
    return d


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_LOG
    if not os.path.exists(path):
        print(f"no log at {path} (card not mounted, or the module never ran)",
              file=sys.stderr)
        return 2
    try:
        text = open(path, encoding="utf-8", errors="replace").read()
    except OSError as e:
        print(f"cannot read {path}: {e}", file=sys.stderr)
        return 2

    d = parse(text)
    print(f"log: {path}  ({len(text.splitlines())} lines)\n")

    if not d["applies"] and not d["restores"]:
        print("the log has no apply/restore line: the module never applied a preset.")
        print("=> set Film -> Native Aspect (MMU) to a ratio, then look again.")
        return 1

    print("presets applied:")
    for idx, name, rc_res, rc in d["applies"]:
        state = "OK" if rc == 0 and rc_res == 0 else f"FAILED (reserve={rc_res}, rc=0x{rc:x})"
        print(f"  [{idx}] {name:22s} {state}")

    if d["restores"]:
        last = d["restores"][-1]
        stock_back = last == (316, 3368, 3368)
        print(f"\nrestore: y0={last[0]} encH={last[1]} h2={last[2]} "
              f"({'stock 16:9 restored' if stock_back else 'NOT stock'})")

    verdict = "UNKNOWN"

    if d["lv_refused"]:
        addr, woff, got, want = d["lv_refused"][-1]
        print(f"\nLiveView window: REFUSED at 0x{addr} (word +{woff}): "
              f"holds {got}, expected {want}")
        print("  the camera's frame row does not match the ROM layout this module")
        print("  was built for. Do NOT force it - re-dump the rows and compare")
        print("  against analysis/qemu_frame_rows_dump.log.")
        verdict = "REFUSED (stock mismatch)"
    elif d["lv_writes"]:
        mode, rows, name = d["lv_writes"][-1]
        want = EXPECT_ROWS.get(mode)
        ok = (want is None or rows == want)
        print(f"\nLiveView window: mode {mode} wrote {rows} row(s) for {name}"
              f"{'' if ok else f' (expected {want}!)'}")
        print("  the log proves the write happened; only your eyes can say whether")
        print("  the picture changed. If it did not, try the other row set and")
        print("  compare the two runs.")
        verdict = "WRITTEN and not overwritten at log time"
        if not ok:
            verdict = "WRITTEN with an unexpected row count"
    elif d["lv_errors"]:
        print(f"\nLiveView window: error -> {d['lv_errors'][-1]}")
        verdict = "ERROR"
    else:
        print("\nLiveView window: NOT TOUCHED - xpan.lv was 0 when the preset was applied.")
        print("  Set Film -> LiveView Native to Main rows (or Alt rows) and re-apply a")
        print("  ratio; that is the only way this log can show a liveview write.")
        verdict = "NOT TOUCHED (xpan.lv = 0 at apply time)"

    print(f"\n=== verdict ===\n  {verdict}\n")
    return 0 if verdict.startswith(("WRITTEN", "REFUSED", "ERROR", "NOT TOUCHED")) else 1


if __name__ == "__main__":
    sys.exit(main())
