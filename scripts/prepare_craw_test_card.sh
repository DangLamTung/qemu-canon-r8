#!/usr/bin/env bash
# Prepare an SD card for the C-RAW (CRX) recording experiment.
#
# Enables ONLY mlv_lite, presets the C-RAW output format and a small 1080p-ish
# session, and clears every stale *.RUN hook so nothing patches at boot. The
# recording itself is still started by the REC button - this script never records.
#
# Results to send back after the session:
#   ML/LOGS/CRAW_TEST.LOG     (written by mlv_lite when the clip stops)
#   ML/LOGS/OGPROBE.LOG       (from the "CRX algsmgr probe (Phase 0)" menu item)
#   the first MLV chunk        (MVI_*.MLV, the first ~20 MB is enough)
#
#   ./scripts/prepare_craw_test_card.sh                 # /Volumes/EOS_DIGITAL
#   ./scripts/prepare_craw_test_card.sh /path/to/card    # staging dir
#   ./scripts/prepare_craw_test_card.sh --format 7       # 12-bit CRX instead of 10
#   ./scripts/prepare_craw_test_card.sh --eject
#
# The card's ML/SETTINGS/MAGIC.CFG is rewritten; the repo copy is never touched.
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
SRC_SD="$HERE/sd_card"
VOL="/Volumes/EOS_DIGITAL"
EJECT=0
FORMAT=6          # 6 = 10-bit CRX, 7 = 12-bit CRX

while [ $# -gt 0 ]; do
    case "$1" in
        --eject)  EJECT=1; shift ;;
        --format) FORMAT="${2:?--format needs 6 or 7}"; shift 2 ;;
        -*) echo "unknown option: $1" >&2; exit 2 ;;
        *)  VOL="$1"; shift ;;
    esac
done

[ "$FORMAT" = 6 ] || [ "$FORMAT" = 7 ] || { echo "--format must be 6 or 7" >&2; exit 2; }

[ -d "$VOL/ML/MODULES" ] || { echo "not an ML card: $VOL" >&2; exit 1; }
for f in "$SRC_SD/ML/MODULES/mlv_lite.mo" "$SRC_SD/ML/MODULES/ogprobe.mo" \
         "$SRC_SD/autoexec.bin" "$SRC_SD/ML/MODULES/R8_150.sym"; do
    [ -f "$f" ] || { echo "missing $f (run build_r8_ml.sh)" >&2; exit 1; }
done

# The staged autoexec/sym pair must match the current build or no module loads.
if [ -f "$HERE/ml_build_r8_150/platform/R8.150/build/autoexec.bin" ]; then
    cmp -s "$SRC_SD/autoexec.bin" "$HERE/ml_build_r8_150/platform/R8.150/build/autoexec.bin" \
        || { echo "staged autoexec.bin is not the current build" >&2; exit 1; }
    cmp -s "$SRC_SD/ML/MODULES/R8_150.sym" "$HERE/ml_build_r8_150/platform/R8.150/build/R8_150.sym" \
        || { echo "staged R8_150.sym does not match the staged autoexec" >&2; exit 1; }
fi

WAV="$VOL/UIA.WAV"
wav_before=""
[ -f "$WAV" ] && wav_before="$(shasum -a 256 "$WAV" | awk '{print $1}')"

echo "card: $VOL"
echo "copying modules + autoexec + symbols ..."
install -m 0644 "$SRC_SD/autoexec.bin"                 "$VOL/autoexec.bin"
install -d "$VOL/ML/MODULES" "$VOL/ML/SETTINGS" "$VOL/ML/LOGS"
install -m 0644 "$SRC_SD/ML/MODULES/R8_150.sym"        "$VOL/ML/MODULES/R8_150.sym"
install -m 0644 "$SRC_SD/ML/MODULES/mlv_lite.mo"       "$VOL/ML/MODULES/mlv_lite.mo"
install -m 0644 "$SRC_SD/ML/MODULES/ogprobe.mo"        "$VOL/ML/MODULES/ogprobe.mo"

echo "clearing stale run hooks and module enables ..."
rm -f "$VOL"/ML/SETTINGS/*.RUN
rm -f "$VOL"/ML/SETTINGS/*.en
: > "$VOL/ML/SETTINGS/mlv_lite.en"
: > "$VOL/ML/SETTINGS/ogprobe.en"
rm -f "$VOL"/ML/MODULES/LOADING.LCK

echo "writing configs (module configs live in ML/SETTINGS/<module>.cfg) ..."
cat > "$VOL/ML/SETTINGS/MAGIC.CFG" <<'EOF'
module.ignore_crashes = 1
EOF
# mlv_lite's own config: output_format 6 = 10-bit CRX, 7 = 12-bit CRX
cat > "$VOL/ML/SETTINGS/mlv_lite.cfg" <<EOF
raw.output_format = $FORMAT
raw.res_x = 4
raw.res_x_fine = 0
raw.aspect.ratio = 10
raw.use.dram3.memory = 1
# C-RAW: encode from Canon's RAW LV surface (1) or from the mlv_lite DRAM3 slot
# (0, default, the known-good addresses). Leave 0 for the first test run.
craw.direct = ${CRAW_DIRECT:-0}
EOF

echo "removing any previous experiment output ..."
rm -f "$VOL"/ML/LOGS/CRAW_TEST.LOG "$VOL"/ML/LOGS/OGPROBE.LOG
rm -f "$VOL"/ML/LOGS/CRASH*.LOG

if [ -n "$wav_before" ]; then
    wav_after="$(shasum -a 256 "$WAV" | awk '{print $1}')"
    [ "$wav_before" = "$wav_after" ] || { echo "UIA.WAV CHANGED - aborting" >&2; exit 1; }
    echo "UIA.WAV untouched"
fi

echo
echo "card ready. Output format = $([ "$FORMAT" = 6 ] && echo '10-bit CRX' || echo '12-bit CRX')"
echo
echo "Session (see analysis/CRAW_TEST_PROTOCOL.md):"
echo "  1. boot, wait for ML"
echo "  2. Debug -> 'CRX algsmgr probe (Phase 0)'   (once, optional but useful)"
echo "  3. Movie mode, 1080p 25p, press REC for ~10 s, stop"
echo "  4. send back: ML/LOGS/CRAW_TEST.LOG, ML/LOGS/OGPROBE.LOG, first MVI_*.MLV"
echo "  5. analyse with: ./scripts/analyze_craw_test.py CRAW_TEST.LOG"

if [ "$EJECT" = 1 ]; then
    sync
    diskutil eject "$VOL" >/dev/null 2>&1 || true
    echo "ejected $VOL"
fi
