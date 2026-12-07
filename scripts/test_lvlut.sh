#!/bin/bash
# Regression test for lvlut: the realtime 3D LUT writer.
#
# lvlut replaces the C-Log 3 "Lucky" cube in the develop path, which feeds both
# LiveView and the recorded movie. A silent regression here would ship a camera
# that either ignores the look or, worse, writes a corrupt cube - so this test
# drives the module headlessly in QEMU and asserts on LVLUT.LOG:
#
#   1. a single-cube payload (62 500 B) applies in 2 MMU chunks and the readback
#      shows the LOOK values (not the stock ones);
#   2. the all-three payload (187 500 B) applies in 4 chunks and, when generated
#      as identity, the readback still equals the stock cube.
#
#   ./scripts/test_lvlut.sh
set -uo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
QEMU="$HERE/qemu-eos-master/build/qemu-system-arm"
FLASH="$HERE/qemu_model/flash"
ML_BIN="$HERE/build_R8_150_menu/autoexec.bin"
SRC_SD="$HERE/sd_card"
ROM="$HERE/qemu_model/flash/gang100.bin"
WAIT="${R8_LVLUT_WAIT:-26}"

fail() { printf '\033[31m[FAIL]\033[0m %s\n' "$1" >&2; exit 1; }
ok()   { printf '\033[32m[ ok ]\033[0m %s\n' "$1"; }

for f in "$QEMU" "$ROM" "$ML_BIN" "$SRC_SD/ML/MODULES/lvlut.mo"; do
    [ -f "$f" ] || fail "missing $f"
done

TMP="$(mktemp -d /tmp/r8_lvlut_test.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

# A 17^3 warm+contrast look, used to prove the cube really changes.
python3 - "$TMP/warm.cube" <<'PY'
import sys
n = 17
out = ["# warm+contrast look", "LUT_3D_SIZE %d" % n]
for b in range(n):
    for g in range(n):
        for r in range(n):
            R, G, B = r / (n - 1), g / (n - 1), b / (n - 1)
            f = lambda x: min(1.0, max(0.0, (x - 0.5) * 1.15 + 0.5))
            R, G, B = f(R) * 1.06, f(G), f(B) * 0.94
            out.append("%.6f %.6f %.6f" % (min(1, R), min(1, G), min(1, B)))
open(sys.argv[1], "w").write("\n".join(out) + "\n")
PY
[ -f "$TMP/warm.cube" ] || fail "could not generate warm.cube"

python3 "$HERE/scripts/lut_make.py" --index 0   --cube "$TMP/warm.cube" --out "$TMP/one.lut"  >/dev/null || fail "lut_make --index 0"
python3 "$HERE/scripts/lut_make.py" --index all --out "$TMP/all_identity.lut"                   >/dev/null || fail "lut_make --index all"
[ "$(stat -f%z "$TMP/one.lut")" = "62500" ]  || fail "one.lut is not 62500 bytes"
[ "$(stat -f%z "$TMP/all_identity.lut")" = "187500" ] || fail "all_identity.lut is not 187500 bytes"

run_case() {
    local tag="$1" lut="$2"
    local sd="$TMP/sd_$tag"
    rm -rf "$sd"
    cp -R "$SRC_SD" "$sd"
    mkdir -p "$sd/ML/SETTINGS" "$sd/ML/LOGS" "$sd/ML/LUT"
    cp "$lut" "$sd/ML/LUT/look.lut"
    : > "$sd/ML/SETTINGS/lvlut.en"
    : > "$sd/ML/SETTINGS/LVLUT.RUN"
    printf 'module.ignore_crashes = 1\n' > "$sd/ML/SETTINGS/MAGIC.CFG"

    ( cd "$FLASH" && exec env \
        R8_NO_GRAB=1 R8_KB=1 R8_CCINIT_FEED=1 R8_BOOTREASON=1 R8_SKIP_AKASHI=1 \
        R8_HPCOPY_EMU=1 R8_STUB_FONTS=1 R8_STUB_DBG=1 R8_HWTIMER=1 \
        R8_INTC_TICK=32 R8_INTC_TICK_MS=10 R8_A000_ID=27 R8_MEMIF_MASK=1 \
        R8_OLC_FORCE=1 R8_NO_ALERT=1 R8_OPEN_MENU=3 R8_SENSOR=1 R8_ML_XCM=1 \
        R8_PF3_SIM=0 R8_ML_BIN="$ML_BIN" R8_SD_DIR="$sd" \
        "$QEMU" -M canon-r8 -m 1G -display none ) >"$TMP/qemu_$tag.log" 2>&1 &
    local qpid=$!
    sleep "$WAIT"
    kill "$qpid" 2>/dev/null
    wait "$qpid" 2>/dev/null
    pkill -x qemu-system-arm 2>/dev/null || true
    sleep 1
    [ -f "$sd/ML/LOGS/LVLUT.LOG" ] || fail "$tag: no LVLUT.LOG (module did not run)"
    cat "$sd/ML/LOGS/LVLUT.LOG"
}

echo "=== case 1: one cube + warm look (62 500 B) ==="
LOG1="$(run_case one "$TMP/one.lut")"
echo "$LOG1"
echo "$LOG1" | grep -q "size=62500 chunks=2 rc_res=0 rc=0" \
    || fail "case 1: expected 2 chunks and rc=0"
echo "$LOG1" | grep -q "verify ok=3 bad=0" \
    || fail "case 1: readback did not match the payload"
MID1="$(echo "$LOG1" | sed -n 's/.*\[mid\]=0x\([0-9A-F]*\).*/\1/p')"
[ -n "$MID1" ] || fail "case 1: no [mid] in the verify line"
[ "$MID1" != "20000000" ] \
    || fail "case 1: [mid] is still the stock value - the look was NOT written"
ok "one cube: look written ([mid]=0x$MID1 != stock 0x20000000)"

echo "=== case 2: all three cubes, identity (187 500 B) ==="
LOG2="$(run_case all "$TMP/all_identity.lut")"
echo "$LOG2"
echo "$LOG2" | grep -q "size=187500 chunks=4 rc_res=0 rc=0" \
    || fail "case 2: expected 4 chunks and rc=0"
echo "$LOG2" | grep -q "verify ok=3 bad=0" \
    || fail "case 2: readback did not match the payload"
echo "$LOG2" | grep -q "\[mid\]=0x20000000" \
    || fail "case 2: identity payload did not reproduce the stock middle sample"
ok "all three cubes: 4 chunks applied, identity reproduces the stock cube"

echo "=== case 3: wrong payload size must be refused ==="
head -c 1000 /dev/zero > "$TMP/bad.lut"
LOG3="$(run_case bad "$TMP/bad.lut")"
echo "$LOG3"
echo "$LOG3" | grep -q "is 1000 bytes, expected 62500 or 187500" \
    || fail "case 3: a 1000-byte file was not refused"
echo "$LOG3" | grep -q "apply base=" && fail "case 3: patches were applied from a bad payload"
ok "wrong payload size refused, nothing patched"

[ "$(pgrep -x qemu-system-arm | wc -l | tr -d ' ')" = "0" ] || fail "qemu still running"
ok "lvlut: realtime 3D LUT writer behaves correctly"
