#!/usr/bin/env python3
"""Guard against property-id mixups in platform/R8.150/property_whitelist.h.

Why this exists: PROP_MOVIE_SOUND_RECORD is 0x2050015 on 5D2 but 0x205000E on
DIGIC X (src/property.h #ifdef CONFIG_5D2). Writing the 5D2 id on R8 silently
does nothing, and a hardcoded id hid that for a whole debugging round.

Checks
  1. every macro used in the whitelist is actually defined in src/property.h;
  2. the macro is not defined inside a camera-specific #ifdef the R8 build does
     not satisfy (CONFIG_5D2, CONFIG_5D3, ...);
  3. raw numeric ids in the whitelist are reported so they get reviewed.

Usage: python3 scripts/lint_prop_ids.py
"""
import re
import sys

WL = "ml_build_r8_150/platform/R8.150/property_whitelist.h"
PH = "ml_build_r8_150/src/property.h"

# #ifdefs that are NOT satisfied by the R8 build
FOREIGN = {"CONFIG_5D2", "CONFIG_5D3", "CONFIG_5DC", "CONFIG_40D", "CONFIG_50D",
           "CONFIG_500D", "CONFIG_550D", "CONFIG_600D", "CONFIG_60D", "CONFIG_650D",
           "CONFIG_6D", "CONFIG_70D", "CONFIG_700D", "CONFIG_7D", "CONFIG_5D4",
           "CONFIG_EOSM", "CONFIG_100D", "CONFIG_M50", "CONFIG_DIGIC_45"}


def parse_property_h(path):
    """macro -> list of (value, tuple of enclosing #if expressions in order)."""
    out = {}
    stack = []
    for line in open(path, errors="replace"):
        s = line.strip()
        m = re.match(r"#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)", s)
        if m:
            kind, rest = m.group(1), m.group(2).strip()
            if kind in ("ifdef", "if"):
                stack.append(rest)
            elif kind == "ifndef":
                stack.append("!" + rest)
            elif kind == "else":
                if stack:
                    stack[-1] = "!(" + stack[-1] + ")"
            elif kind == "endif":
                if stack:
                    stack.pop()
            continue
        d = re.match(r"#\s*define\s+(PROP_[A-Z0-9_]+)\s+(0x[0-9A-Fa-f]+|\d+)", s)
        if d:
            out.setdefault(d.group(1), []).append((int(d.group(2), 0), tuple(stack)))
    return out


def main():
    props = parse_property_h(PH)
    errors, warnings, raw = [], [], []

    for lineno, line in enumerate(open(WL, errors="replace"), 1):
        code = line.split("//")[0]
        for m in re.finditer(r"\b(PROP_[A-Z0-9_]+)\b", code):
            name = m.group(1)
            if name not in props:
                errors.append(f"{WL}:{lineno}: {name} is not defined in {PH}")
                continue
            # keep every definition as (value, enclosing conditions); the R8 build
            # satisfies the one whose conditions do not require a foreign camera
            ok = None
            for val, conds in props[name]:
                foreign = [c for c in conds if any(f in c and not c.startswith("!") for f in FOREIGN)]
                if not foreign:
                    ok = val
                    break
            if ok is None:
                allv = ", ".join(f"0x{v:X}" for v, _ in props[name])
                errors.append(
                    f"{WL}:{lineno}: {name} has no definition valid for R8 in {PH} "
                    f"(candidates: {allv})")
        for m in re.finditer(r"\b0[xX][0-9A-Fa-f]+\b", code):
            raw.append(f"{WL}:{lineno}: raw id {m.group(0)} - prefer a PROP_* macro")

    for w in raw:
        warnings.append(w)

    if warnings:
        print("[warn] " + "\n[warn] ".join(warnings))
    if errors:
        print("[FAIL] " + "\n[FAIL] ".join(errors))
        return 1
    print(f"[PASS] lint_prop_ids.py: whitelist ids resolve and are R8-valid "
          f"({len(props)} PROP_* macros scanned)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
