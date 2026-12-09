#!/usr/bin/env python3
"""Parse ML/LOGS/OGPROBE.LOG for the property-write verdict.

Answers the only question left for the CONFIG_PROP_REQUEST_CHANGE work:
  * what length does Canon report for each property ML wants to write?
  * does a real write get accepted by Canon (ACCEPTED) or dropped (IGNORED)?

Usage:
    python3 scripts/parse_prop_probe.py /Volumes/EOS_DIGITAL/ML/LOGS/OGPROBE.LOG
"""
import re
import sys


def sections(text, title):
    """Body of every '---- <title> ----' block.

    Older builds did not close the length table with '---- end ----', so the
    body runs until the next '----'/'====' marker or EOF.
    """
    pat = re.compile(
        r"----\s*%s\s*----(.*?)(?:----\s*end\s*----|----\s*[a-z]|====|\Z)"
        % re.escape(title), re.S)
    return pat.findall(text)


def parse_len_table(text):
    rows = []
    for body in sections(text, "prop length table"):
        enabled = re.search(r"write_enabled=(\d+)", body)
        for m in re.finditer(r"0x([0-9A-Fa-f]{8})\s+len=(\d+)\s+value=(-?\d+)\s+read=(\w+)\s*(.*)", body):
            rows.append({
                "id": int(m.group(1), 16),
                "len": int(m.group(2)),
                "value": int(m.group(3)),
                "read_ok": m.group(4) == "ok",
                "name": m.group(5).strip(),
            })
        if enabled:
            rows and rows[-1].__setitem__("write_enabled", int(enabled.group(1)))
    return rows


def parse_write_test(text):
    out = []
    for body in sections(text, "prop write test"):
        # Multi-property format: "-- 0xXXXXXXXX Name (canon_len=N) --"
        subs = list(re.finditer(r"--\s*0x([0-9A-Fa-f]{8})\s+([^(]+?)\s*\(canon_len=(\d+)\)\s*--", body))
        if subs:
            for idx, m in enumerate(subs):
                chunk = body[m.end():subs[idx + 1].start() if idx + 1 < len(subs) else len(body)]
                rec = {
                    "prop": int(m.group(1), 16),
                    "name": m.group(2).strip(),
                    "canon_len": int(m.group(3)),
                }
                mr = re.search(r"read before: orig=(-?\d+)\s+len=(\d+)", chunk)
                if mr:
                    rec["orig"] = int(mr.group(1))
                    rec["read_len"] = int(mr.group(2))
                mw = re.search(r"wrote (-?\d+) -> read back (-?\d+)\s+\((ACCEPTED|IGNORED)\)", chunk)
                if mw:
                    rec["wrote"] = int(mw.group(1))
                    rec["read_back"] = int(mw.group(2))
                    rec["verdict"] = mw.group(3)
                elif "refused by ML whitelist" in chunk:
                    rec["refused_canon_len"] = rec["canon_len"]
                out.append(rec)
            continue
        # Legacy single-property format
        rec = {}
        m = re.search(r"prop=0x([0-9A-Fa-f]{8})\s+write_enabled=(\d+)\s+canon_len=(\d+)", body)
        if m:
            rec["prop"] = int(m.group(1), 16)
            rec["write_enabled"] = int(m.group(2))
            rec["canon_len"] = int(m.group(3))
        m = re.search(r"read before: orig=(-?\d+)\s+len=(\d+)", body)
        if m:
            rec["orig"] = int(m.group(1))
            rec["read_len"] = int(m.group(2))
        m = re.search(r"wrote (-?\d+) -> read back (-?\d+)\s+\((ACCEPTED|IGNORED)\)", body)
        if m:
            rec["wrote"] = int(m.group(1))
            rec["read_back"] = int(m.group(2))
            rec["verdict"] = m.group(3)
        m = re.search(r"prop_write_int refused \(canon_len=(\d+)\)", body)
        if m:
            rec["refused_canon_len"] = int(m.group(1))
        out.append(rec)
    return out


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    text = open(sys.argv[1], errors="replace").read()

    lens = parse_len_table(text)
    tests = parse_write_test(text)

    print("=== property length table ===")
    if not lens:
        print("  (not in the log - run Debug -> Prop length table on the camera)")
    for r in lens:
        flag = "" if r["read_ok"] else "   <- Canon has no value"
        print(f"  0x{r['id']:08X}  len={r['len']:<3} value={r['value']:<10} {r['name']}{flag}")

    print("\n=== prop write test ===")
    if not tests:
        print("  (not in the log - run Debug -> Prop write test on the camera)")
    for r in tests:
        if "verdict" in r:
            print(f"  0x{r['prop']:08X} canon_len={r['canon_len']} orig={r.get('orig')} "
                  f"wrote={r['wrote']} read_back={r['read_back']} -> {r['verdict']}")
        elif "refused_canon_len" in r:
            print(f"  0x{r['prop']:08X} canon_len={r['refused_canon_len']} -> refused "
                  f"(property not published / not whitelisted)")

    print("\n=== verdict ===")
    if not tests:
        print("  NEEDS HARDWARE RUN")
    else:
        acc = [r for r in tests if r.get("verdict") == "ACCEPTED"]
        ign = [r for r in tests if r.get("verdict") == "IGNORED"]
        ref = [r for r in tests if "refused_canon_len" in r]
        if acc:
            print("  WRITES WORK: Canon accepted the change -> CONFIG_PROP_REQUEST_CHANGE is solved.")
            print("  Next: set 'prop.extra = 1' in MAGIC.CFG and test WB/ISO from the ML menu.")
        elif ign:
            print("  WRITES REACH CANON BUT ARE DROPPED (IGNORED).")
            print("  Next: use the direct-call route for that property instead of a property write.")
        elif ref:
            print("  NO WRITE ATTEMPTED: the test property is not published on this body.")
            print("  Next: run 'Prop length table' and pick an id with len>0.")
        else:
            print("  inconclusive")
    return 0


if __name__ == "__main__":
    sys.exit(main())
