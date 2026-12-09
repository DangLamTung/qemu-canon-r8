#!/usr/bin/env python3
"""Lint every ML module for mistakes this project has already been burned by.

Each rule below comes from a real incident recorded in
analysis/R8_MENU_CLEANUP_PLAN.md; the point is to stop the same bug from coming
back in a different module.

R1  log buffer overflow must not `return` silently
        (ogate + xpan + mmutest all lost log lines this way: a 2-4 KB buffer
         filled up and every later line vanished with no sign in the file)
R2  no `%u` in snprintf
        (ML's vsnprintf has no unsigned conversion; a refusal line printed
         garbage and the log analyser could not parse it)
R3  no field width such as `%-24s` / `%08s`
        (ML's vsnprintf ignores width and prints the format literally)
R4  no task_create() inside MODULE_INIT
        (crashes on R8 1.5.0)
R5  xpan_mmu must register no CBR at all
        (CBR_VSYNC drawing caused 21 real crashes)
R6  no Unpatch/apply of a patch array that can contain holes
        (ogate built p[i] with gaps -> apply_patches(p, 1) failed with rc=1)
R7  no call to FA_ModeChange (0xE03037D2) from a module
        (it did not return in QEMU -> would hang the camera)

    ./scripts/lint_ml_modules.py
Exit 0 = clean, 1 = violations.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODDIR = os.path.join(ROOT, "ml_build_r8_150", "modules")

# modules that legitimately differ from the default rules
XPAN = "xpan_mmu.c"

# Known, documented exceptions: (relative path, rule) -> reason.
# A stale entry (violation no longer present) is reported as a failure so the
# list cannot rot.
KNOWN = {
}


def strip_comments(src):
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//[^\n]*", "", src)
    return src


def check_file(path):
    name = os.path.basename(path)
    raw = open(path, encoding="utf-8", errors="replace").read()
    code = strip_comments(raw)
    bad = []

    # R1: silent drop on buffer overflow - two shapes:
    #   (a) `if (... sizeof(xbuf) ...) return;`
    #   (b) `if (room <= 0) return;`  (room computed from the buffer size)
    for m in re.finditer(r"if\s*\([^)]*sizeof\s*\(\s*\w*buf\w*\s*\)[^)]*\)\s*\{?\s*return\s*;", code):
        bad.append(("R1", "log buffer overflow does 'return' silently", m.start()))
    for m in re.finditer(r"if\s*\(\s*room\s*<=\s*0\s*\)\s*\{?\s*return\s*;", code):
        bad.append(("R1", "log buffer overflow does 'return' silently (room<=0)", m.start()))

    # R2: %u in a printf-family call
    for m in re.finditer(r"\b(?:snprintf|bmp_printf|NotifyBox|dbg_printf|qprintf)\s*\(", code):
        tail = code[m.start():m.start() + 400]
        if re.search(r'"[^"]*%[0-9\-\.]*u', tail):
            bad.append(("R2", "ML printf uses %u (no unsigned conversion)", m.start()))

    # R3: width that needs padding with spaces (%-Ns, %5d). Zero padding (%08X) is
    # supported by ML's vsnprintf and is used everywhere; only these two break.
    for m in re.finditer(r'"[^"\n]*%(-[0-9]+|[1-9][0-9]*[dsf])', code):
        bad.append(("R3", "format width needs space padding (ML ignores it)", m.start()))

    # R4: task_create inside MODULE_INIT (brace-matched body, not a lazy regex)
    m = re.search(r"MODULE_INIT\s*\(\s*(\w+)\s*\)", code)
    if m:
        fn = m.group(1)
        fm = re.search(r"(?:static\s+)?unsigned\s+int\s+" + fn + r"\s*\([^)]*\)\s*\{", code)
        if fm:
            i = code.index("{", fm.start())
            depth = 0
            for j in range(i, len(code)):
                if code[j] == "{":
                    depth += 1
                elif code[j] == "}":
                    depth -= 1
                    if depth == 0:
                        body = code[i:j]
                        if "task_create" in body:
                            bad.append(("R4", "task_create() inside MODULE_INIT", i))
                        break

    # R5: no CBR in xpan_mmu
    if name == XPAN and "MODULE_CBR" in code:
        bad.append(("R5", "xpan_mmu registers a CBR (caused 21 crashes)", 0))

    # R6: apply_patches(p, COUNT) where p may have holes - look for the pattern
    #     p[i].addr = ... (indexed by loop var) followed by apply_patches(p, N)
    if re.search(r"apply_patches\s*\(\s*p\s*,\s*\(?\s*(?!row_count)[A-Z_0-9]+\s*\)?\s*\)", code):
        # only a problem if the array is filled with p[i] inside a filtered loop
        if re.search(r"continue;", code) and re.search(r"p\[i\]\.addr\s*=", code):
            bad.append(("R6", "patch array may contain holes (fill p[n++], not p[i])", 0))

    # R7: calling FA_ModeChange
    if re.search(r"OG_FN_FA_MODE_CHANGE|0xE03037D2", code):
        bad.append(("R7", "calls FA_ModeChange (hangs; removed in round 111)", 0))

    return bad


# The modules this project actually builds for R8 (see scripts/build_r8_ml.sh).
# Upstream ML modules that are not built here (tcc, lua, io_crypt, ...) are left
# alone: their printf usage never runs on this camera.
BUILT = [
    "bench/bench.c", "bench/card_bench.c", "bench/mem_bench.c", "bench/mem_perf.c",
    "crop_rec/crop_rec.c", "file_man/file_man.c", "silent/silent.c", "silent/lossless.c",
    "raw_video/mlv_lite/mlv_lite.c",
    "fsgui/fsgui.c", "audiose/audiose.c", "xpan_mmu/xpan_mmu.c", "fspost/fspost.c",
    "ogprobe/ogprobe.c", "ogate/ogate.c", "batt_v/batt_v.c",
    "craw_rec/craw_rec.c",
]


def main():
    files = []
    for rel in BUILT:
        fp = os.path.join(MODDIR, rel)
        if os.path.exists(fp):
            files.append(fp)
    if not files:
        print("no module sources found", file=sys.stderr)
        return 2

    total = 0
    seen_known = set()
    for path in files:
        bad = check_file(path)
        rel = os.path.relpath(ROOT, ROOT)
        rel = os.path.relpath(path, os.path.join(ROOT, "ml_build_r8_150", "modules"))
        if not bad:
            print(f"[ ok ] {rel}")
            continue
        for rule, why, pos in bad:
            key = (rel, rule)
            if key in KNOWN:
                seen_known.add(key)
                print(f"[warn] {rel}: {rule} allowed - {KNOWN[key]}")
                continue
            total += 1
            print(f"[FAIL] {rel}: {rule} {why}")

    for key in KNOWN:
        if key not in seen_known:
            total += 1
            print(f"[FAIL] stale allowlist entry {key}: the violation is gone, remove it")
    print()
    if total:
        print(f"[FAIL] lint_ml_modules.py: {total} violation(s)")
        return 1
    print(f"[PASS] lint_ml_modules.py: {len(files)} module source(s) clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
