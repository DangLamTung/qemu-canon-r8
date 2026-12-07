#!/usr/bin/env bash
# Automated regression & lifecycle test suite for Canon EOS R8 (1.5.0):
#   1. boot-audit     - Read-only ROM audit (7 BR_* boot hooks, RESTARTSTART, MMU, 118 stubs.S)
#   2. lv             - Canon LiveView + synthetic sensor (no ML)
#   3. ml-xcm         - Bilal dedicated XCM[2] Hello World (autoexec_new.bin) + Ximr validator
#   4. ml-menu        - Full ML Menu open + tab/item navigation (autoexec.bin + .mo) + Ximr validator
#   5. ml-global-draw - ML Global Draw + XPan 2.71:1 cropmarks in pure LiveView + Ximr validator
#   6. ml-lifecycle   - Full LV -> Menu -> Tab -> Close -> LV_OVERLAYS_MODE(0 clear -> 3 redraw)
#   7. ml-modules     - ML Menu Modules tab: full-screen menu (nz>=300000) + every .mo loaded cleanly
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
QEMU="$HERE/qemu-eos-master/build/qemu-system-arm"
FLASH="$HERE/qemu_model/flash"
SD_DIR="$HERE/sd_card"
ML_XCM_BIN="$HERE/build_R8_150_helloworld/autoexec_new.bin"
ML_MENU_BIN="$HERE/build_R8_150_menu/autoexec.bin"
ML_SYM="$SD_DIR/ML/MODULES/R8_150.sym"
AUDIT_PY="$HERE/scripts/audit_r8_150_rom.py"
LIFECYCLE_PNG="$HERE/analysis/frame_ml_lifecycle.png"
MODULES_PNG="$HERE/analysis/frame_ml_modules.png"

for req in "$QEMU" "$FLASH/gang100.bin" "$ML_XCM_BIN" "$ML_MENU_BIN" "$ML_SYM" "$AUDIT_PY"; do
    if [ ! -f "$req" ]; then
        echo "[FAIL] Missing required file: $req" >&2
        exit 1
    fi
done

FILTER="${1:-all}"
TMP_DIR="/tmp/r8_suite"
mkdir -p "$TMP_DIR"

run_boot_audit() {
    local log="$TMP_DIR/boot-audit.log"
    echo "=== Running [boot-audit] ==="
    if python3 "$AUDIT_PY" >"$log" 2>&1; then
        local ok_cnt
        ok_cnt="$(grep -c '^\[OK\]' "$log" || true)"
        echo "[PASS] boot-audit (checks OK=$ok_cnt, errors=0)"
        return 0
    else
        cat "$log"
        echo "[FAIL] boot-audit"
        return 1
    fi
}

run_case() {
    local name="$1"
    local dump_at="$2"
    local timeout_s="$3"
    local require_xcm="$4"
    local require_xpan="$5"
    local require_lifecycle="$6"
    local save_png="$7"
    shift 7

    local ppm="$TMP_DIR/${name}.ppm"
    local log="$TMP_DIR/${name}.log"
    rm -f "$ppm" "$log"

    echo "=== Running [$name] (dump_at=${dump_at}ms, timeout=${timeout_s}s) ==="
    python3 - "$name" "$dump_at" "$timeout_s" "$require_xcm" "$require_xpan" "$require_lifecycle" "$save_png" "$ppm" "$log" "$QEMU" "$FLASH" "$@" <<'PY'
import os, re, subprocess, sys, time

(name, dump_at, timeout_s, req_xcm, req_xpan, req_life,
 save_png, ppm, log_path, qemu_bin, flash_dir, *extra_kv) = sys.argv[1:]
dump_at = int(dump_at)
timeout_s = int(timeout_s)
req_xcm = int(req_xcm)
req_xpan = int(req_xpan)
req_life = int(req_life)

env = os.environ.copy()
env.update({
    "R8_NO_GRAB": "1",
    "R8_KB": "1",
    "R8_CCINIT_FEED": "1",
    "R8_BOOTREASON": "1",
    "R8_SKIP_AKASHI": "1",
    "R8_HPCOPY_EMU": "1",
    "R8_STUB_FONTS": "1",
    "R8_STUB_DBG": "1",
    "R8_HWTIMER": "1",
    "R8_INTC_TICK": "32",
    "R8_INTC_TICK_MS": "10",
    "R8_A000_ID": "27",
    "R8_MEMIF_MASK": "1",
    "R8_OPEN_MENU": "3",
    "R8_OLC_FORCE": "1",
    "R8_NO_ALERT": "1",
    "R8_SENSOR": "1",
    "R8_FINAL_DUMP": ppm,
    "R8_DUMP_AT": str(dump_at),
})
for kv in extra_kv:
    k, v = kv.split("=", 1)
    env[k] = v

with open(log_path, "wb") as logf:
    p = subprocess.Popen(
        [qemu_bin, "-M", "canon-r8", "-m", "1G", "-display", "none"],
        cwd=flash_dir, env=env, stdout=logf, stderr=subprocess.STDOUT
    )
    t0 = time.time()
    dumped_at = None
    while time.time() - t0 < timeout_s:
        if os.path.exists(ppm) and os.path.getsize(ppm) >= 1036800:
            if dumped_at is None:
                dumped_at = time.time()
            elif time.time() - dumped_at >= 0.5:
                break
        if p.poll() is not None:
            break
        time.sleep(0.25)
    if p.poll() is None:
        p.terminate()
        try:
            p.wait(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()

elapsed = time.time() - t0
log_txt = open(log_path, "rb").read().decode("utf-8", errors="replace")
assert_lines = [l for l in log_txt.splitlines() if "assert" in l.lower()]
errors = []

if len(assert_lines) > 0:
    errors.append(f"ASSERT lines={len(assert_lines)}: {assert_lines[0]}")

if not os.path.exists(ppm):
    errors.append("Missing R8_FINAL_DUMP PPM")
else:
    data = open(ppm, "rb").read()
    hdr_end = data.split(b"\n", 3)
    if len(hdr_end) < 4 or hdr_end[0] != b"P6":
        errors.append("Invalid PPM header")
    else:
        w, h = map(int, hdr_end[1].split())
        rgb = hdr_end[3]
        if (w, h) != (720, 480) or len(rgb) != 720 * 480 * 3:
            errors.append(f"Unexpected PPM geometry {w}x{h} ({len(rgb)} B)")
        else:
            unique_sample = set(rgb[i:i+3] for i in range(0, len(rgb), 300))
            if len(unique_sample) < 4:
                errors.append(f"Frame looks uniform/blank (unique_sample={len(unique_sample)})")
            if req_xpan:
                def row_bar_match(y0, y1):
                    ref = rgb[y0 * w * 3 : y0 * w * 3 + 3]
                    cnt = 0
                    tot = (y1 - y0) * w
                    for y in range(y0, y1):
                        row = rgb[y * w * 3 : (y + 1) * w * 3]
                        for x in range(0, w * 3, 3):
                            if row[x:x+3] == ref:
                                cnt += 1
                    return ref, cnt, tot
                ref_top, top_cnt, top_tot = row_bar_match(0, 107)
                ref_bot, bot_cnt, bot_tot = row_bar_match(373, 480)
                # Canon draws its own status text (07:00, AWB, P, 1/45 ...)
                # INSIDE the bar rows, so a correctly black bar can never be
                # 100% uniform: measured 98.6% on R8. The old 99% threshold
                # only passed because the cropmark used to be white and the
                # white HUD text was indistinguishable from the bar.
                if top_cnt < int(0.95 * top_tot) or bot_cnt < int(0.95 * bot_tot) or ref_top != ref_bot:
                    errors.append(
                        f"XPan bar mismatch top={top_cnt}/{top_tot} ref={list(ref_top)} "
                        f"bot={bot_cnt}/{bot_tot} ref={list(ref_bot)}"
                    )
                if req_life:
                    # Verify no stuck opaque menu background in middle band (107..373)
                    mid_bar_cnt = 0
                    mid_tot = (373 - 107) * w
                    for y in range(107, 373):
                        row = rgb[y * w * 3 : (y + 1) * w * 3]
                        for x in range(0, w * 3, 3):
                            if row[x:x+3] == ref_top:
                                mid_bar_cnt += 1
                    if mid_bar_cnt > int(0.05 * mid_tot):
                        errors.append(f"Middle band occluded: {mid_bar_cnt}/{mid_tot}")
            if save_png:
                subprocess.run(["sips", "-s", "format", "png", ppm, "--out", save_png],
                               check=True, stdout=subprocess.DEVNULL)

nz_max = 0
if req_xcm:
    m = re.findall(r"\[r8\] ML_XCM: composited XCM\[2\].*?\bnz=(\d+)", log_txt)
    if not m or max(int(x) for x in m) == 0:
        errors.append("XCM[2] never composited with nz > 0")
    else:
        nz_max = max(int(x) for x in m)
    xv_ok = re.findall(r"\[r8\] XIMR_VALIDATE: XCM\[2\] OK\b", log_txt)
    xv_fail = re.findall(r"\[r8\] XIMR_VALIDATE: XCM\[2\] FAIL.*", log_txt)
    if not xv_ok:
        errors.append("Missing XIMR_VALIDATE: XCM[2] OK")
    if xv_fail:
        errors.append("; ".join(xv_fail))

if name == "ml-modules":
    # The Modules tab is a full-screen ML menu: it must cover the whole 720x480
    # frame, which is only true when the .mo files actually loaded.
    if nz_max < 300000:
        errors.append(f"ML Menu not full-screen (XCM[2] nz_max={nz_max}, expected >=300000)")
    bad = [l for l in log_txt.splitlines()
           if re.search(r"(?i)(missing symbol|cannot load|symbol file|failed to load|module.*(error|fail))", l)]
    if bad:
        errors.append("Module/symbol load error: " + bad[0])

if req_life:
    states = [(int(nz), int(ov), int(ms)) for nz, ov, ms in re.findall(
        r"\[r8\] ML_XCM_STATE: XCM\[2\] nz=(\d+) ov_mode=(\d+) at (\d+) ms", log_txt
    )]
    # Expected ordered milestones:
    #   1) Menu open (>=300000), 2) Menu close -> GD active (0<nz<300000),
    #   3) LV_OVERLAYS_MODE -> 0 clears XCM[2] (nz==0, ov==0),
    #   4) LV_OVERLAYS_MODE -> 3 restores GD (0<nz<300000, ov==3)
    stage = 0
    for nz, ov, ms in states:
        if stage == 0 and nz >= 300000:
            stage = 1
        elif stage == 1 and 0 < nz < 300000:
            stage = 2
        elif stage == 2 and nz == 0 and ov == 0:
            stage = 3
        elif stage == 3 and 0 < nz < 300000 and ov == 3:
            stage = 4
    if stage != 4:
        errors.append(f"Lifecycle stage reached {stage}/4; states={states}")

if errors:
    print(f"[FAIL] {name} ({elapsed:.1f}s): " + "; ".join(errors))
    sys.exit(1)
else:
    extra = f", XCM[2] nz={nz_max}, XIMR=OK" if req_xcm else ""
    if req_life:
        extra += ", lifecycle=4/4"
    print(f"[PASS] {name} ({elapsed:.1f}s, ASSERT=0, 720x480 OK{extra})")
PY
}

PASS_CNT=0
FAIL_CNT=0

maybe_run() {
    local target="$1"
    shift
    if [ "$FILTER" = "all" ] || [ "$FILTER" = "$target" ]; then
        if [ "$target" = "boot-audit" ]; then
            if run_boot_audit; then
                PASS_CNT=$((PASS_CNT + 1))
            else
                FAIL_CNT=$((FAIL_CNT + 1))
            fi
        else
            if run_case "$target" "$@"; then
                PASS_CNT=$((PASS_CNT + 1))
            else
                # ml-modules is timing sensitive: if the auto-button sequence has
                # not opened the menu by the screenshot point, XCM[2] never reaches
                # the full-screen count and the case fails without any code change
                # (seen once in round 119: nz_max=297590 vs threshold 300000, then
                # two clean re-runs). Retry it once and say so, rather than let a
                # timing artefact look like a regression.
                if [ "$target" = "ml-modules" ]; then
                    echo "[warn] ml-modules failed once, retrying (timing sensitive case)"
                    if run_case "$target" "$@"; then
                        echo "[warn] ml-modules passed on retry (timing flake, not a regression)"
                        PASS_CNT=$((PASS_CNT + 1))
                    else
                        FAIL_CNT=$((FAIL_CNT + 1))
                    fi
                else
                    FAIL_CNT=$((FAIL_CNT + 1))
                fi
            fi
        fi
    fi
}

maybe_run boot-audit
maybe_run lv 9000 20 0 0 0 ""
maybe_run ml-xcm 11000 22 1 0 0 "" "R8_ML_XCM=1" "R8_SD_DIR=$SD_DIR" "R8_ML_BIN=$ML_XCM_BIN"
maybe_run ml-menu 16000 28 1 0 0 "" "R8_ML_XCM=1" "R8_SD_DIR=$SD_DIR" "R8_ML_BIN=$ML_MENU_BIN" "R8_AUTO_BTN=0x14,0x0A,0x09,0x09,0x42,0x42" "R8_AUTO_BTN_MS=8000"
maybe_run ml-global-draw 14000 25 1 1 0 "" "R8_ML_XCM=1" "R8_SD_DIR=$SD_DIR" "R8_ML_BIN=$ML_MENU_BIN"
maybe_run ml-lifecycle 21000 32 1 1 1 "$LIFECYCLE_PNG" "R8_ML_XCM=1" "R8_SD_DIR=$SD_DIR" "R8_ML_BIN=$ML_MENU_BIN" "R8_AUTO_BTN=0x14,0x0A,0x09,0x14" "R8_AUTO_BTN_MS=8000" "R8_OV_CYCLE=14500:0,17500:3"
maybe_run ml-modules 13000 26 1 0 0 "$MODULES_PNG" "R8_ML_XCM=1" "R8_SD_DIR=$SD_DIR" "R8_ML_BIN=$ML_MENU_BIN" "R8_AUTO_BTN=0x14,0x0A" "R8_AUTO_BTN_MS=8000"

echo "=== [lvlut] realtime 3D LUT writer ==="
if "$(dirname "$0")/test_lvlut.sh" >/tmp/r8_lvlut_suite.out 2>&1; then
    PASS_CNT=$((PASS_CNT + 1))
    echo "[PASS] lvlut (1-cube look applied, 3-cube identity reproduces stock)"
else
    FAIL_CNT=$((FAIL_CNT + 1))
    echo "[FAIL] lvlut"
    tail -8 /tmp/r8_lvlut_suite.out
fi

echo "=== [lint] module source rules ==="
if python3 "$(dirname "$0")/lint_ml_modules.py" >/tmp/r8_lint.out 2>&1; then
    PASS_CNT=$((PASS_CNT + 1))
    echo "[PASS] lint_ml_modules.py"
else
    FAIL_CNT=$((FAIL_CNT + 1))
    echo "[FAIL] lint_ml_modules.py"
fi
tail -1 /tmp/r8_lint.out

echo "=== Summary: PASS=$PASS_CNT FAIL=$FAIL_CNT ==="
[ "$FAIL_CNT" -eq 0 ]
