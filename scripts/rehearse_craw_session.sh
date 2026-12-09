#!/usr/bin/env bash
# Rehearse the C-RAW hardware session entirely in QEMU.
#
# The point is that a hardware trip must never be wasted on a broken pipeline, so
# this script performs the exact steps the operator will perform on the camera and
# checks that each link works:
#
#   1. prepare a card with scripts/prepare_craw_card.sh   (safe defaults, arm = 2)
#   2. boot it in QEMU with the CRX ctx snapshot hook armed
#   3. confirm the probe wrote its snapshot block
#   4. run scripts/analyze_crx_ctx.py on that log and confirm it produces a verdict
#
# It does NOT prove anything about Canon's CRaw state (QEMU has no still-photo
# capture path); it proves the measurement machinery is wired correctly.
#
#   ./scripts/rehearse_craw_session.sh            # 40 s QEMU run
#   R8_CRAW_WAIT=60 ./scripts/rehearse_craw_session.sh
set -uo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
QEMU="$HERE/qemu-eos-master/build/qemu-system-arm"
FLASH="$HERE/qemu_model/flash"
ML_BIN="$HERE/build_R8_150_menu/autoexec.bin"
WAIT="${R8_CRAW_WAIT:-40}"
SD="/tmp/r8_craw_rehearse_sd"
LOG="/tmp/r8_craw_rehearse_qemu.log"

fail() { printf '\033[31m[FAIL]\033[0m %s\n' "$1" >&2; exit 1; }
ok()   { printf '\033[32m[ ok ]\033[0m %s\n' "$1"; }

for f in "$QEMU" "$FLASH/gang100.bin" "$ML_BIN" \
         "$HERE/sd_card/ML/MODULES/ogprobe.mo" "$HERE/sd_card/ML/MODULES/craw_rec.mo"; do
    [ -f "$f" ] || fail "missing $f"
done

# ---- 1. prepare a card exactly like the operator would -------------------
rm -rf "$SD"; mkdir -p "$SD/ML/MODULES" "$SD/ML/SETTINGS" "$SD/ML/LOGS" "$SD/ML/SOUNDS"
cp -R "$HERE/sd_card/." "$SD/"
printf 'uia' > "$SD/ML/SOUNDS/UIA.WAV"
"$HERE/scripts/prepare_craw_card.sh" "$SD" > /tmp/r8_craw_rehearse_prep.out 2>&1 \
    || fail "prepare_craw_card.sh failed"
ok "card prepared with prepare_craw_card.sh"

grep -q "^craw_rec.arm = 2$" "$SD/ML/SETTINGS/craw_rec.cfg" \
    || fail "prepared card is not in the safe reuse mode"
[ -f "$SD/ML/SETTINGS/ogprobe.en" ] || fail "prepared card does not enable ogprobe"
[ -f "$SD/ML/SETTINGS/craw_rec.en" ] || fail "prepared card does not enable craw_rec"
ok "card kept the safe defaults (arm = 2, ogprobe + craw_rec only)"

# ---- 2. boot and arm the snapshot hook -----------------------------------
: > "$SD/ML/SETTINGS/CRAWCTX.RUN"
# the harness boots its own ML binary, so pair it with the matching symbol table
[ -f "$HERE/build_R8_150_menu/R8_150.sym" ] && \
    cp -f "$HERE/build_R8_150_menu/R8_150.sym" "$SD/ML/MODULES/R8_150.sym"

echo "=== running QEMU headless for ${WAIT}s ==="
( cd "$FLASH" && exec env \
    R8_NO_GRAB=1 R8_KB=1 R8_CCINIT_FEED=1 R8_BOOTREASON=1 R8_SKIP_AKASHI=1 \
    R8_HPCOPY_EMU=1 R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_HWTIMER=1 \
    R8_INTC_TICK=32 R8_INTC_TICK_MS=10 R8_A000_ID=27 R8_MEMIF_MASK=1 \
    R8_OLC_FORCE=1 R8_NO_ALERT=1 R8_OPEN_MENU=3 R8_SENSOR=1 R8_ML_XCM=1 \
    R8_PF3_SIM=0 R8_ML_BIN="$ML_BIN" R8_SD_DIR="$SD" \
    "$QEMU" -M canon-r8 -m 1G -display none ) >"$LOG" 2>&1 &
QPID=$!
sleep "$WAIT"
kill "$QPID" 2>/dev/null
wait "$QPID" 2>/dev/null
pkill -x qemu-system-arm 2>/dev/null || true
sleep 1

# ---- 3. the probe must have written the snapshot block -------------------
OGP="$SD/ML/LOGS/OGPROBE.LOG"
[ -f "$OGP" ] || fail "ogprobe produced no log"
grep -q -- "---- crx ctx snapshot ----" "$OGP" || fail "snapshot block missing from the log"
grep -q -- "ctx ABSENT" "$OGP" || fail "snapshot did not report a ctx state"
grep -q "LOG TRUNCATED" "$OGP" && fail "probe log overflowed"
ok "snapshot block written and the log did not overflow"

# ---- 4. the analyzer must reach a verdict --------------------------------
python3 "$HERE/scripts/analyze_crx_ctx.py" "$OGP" > /tmp/r8_craw_rehearse_analyze.out 2>&1 \
    || fail "analyze_crx_ctx.py could not process the rehearsal log"
grep -q "VERDICT:" /tmp/r8_craw_rehearse_analyze.out \
    || fail "analyze_crx_ctx.py produced no verdict"
ok "analyze_crx_ctx.py produced a verdict ($(grep -m1 'VERDICT:' /tmp/r8_craw_rehearse_analyze.out))"

grep -qi "ASSERT" "$LOG" && printf '\033[33m[note]\033[0m QEMU logged an ASSERT (expected in emulation, check detail)\n' || true

echo
echo "[PASS] rehearse_craw_session.sh: the hardware measurement pipeline is wired end to end"
echo "  log     : $OGP"
echo "  verdict : $(grep -m1 'VERDICT:' /tmp/r8_craw_rehearse_analyze.out)"
echo "  next    : run this same sequence on the R8 and send ML/LOGS/OGPROBE.LOG"
