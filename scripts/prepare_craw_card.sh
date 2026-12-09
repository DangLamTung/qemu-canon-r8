#!/usr/bin/env bash
# Prepare an SD card for one C-RAW / CRX video research session.
#
# Removes variables: only the read-only probe (ogprobe) and the recorder skeleton
# (craw_rec) are enabled, craw_rec runs in SAFE reuse mode (arm = 2, it never calls
# Canon's CRaw code), and every stale *.RUN hook is deleted so nothing patches or
# records at boot.
#
# The session collects the 3-point measurement from
# analysis/R8_CRAW_RE_MAP.md section 42.3:
#   (a) Movie LiveView, before any still photo
#   (b) right after ONE still photo (that is what makes Canon build the CRaw ctx)
#   (c) back in Movie LiveView (does the ctx survive the mode switch?)
#
#   ./scripts/prepare_craw_card.sh                # /Volumes/EOS_DIGITAL
#   ./scripts/prepare_craw_card.sh /path/to/card
#   ./scripts/prepare_craw_card.sh --eject
#
# Refuses a card that does not look like an ML card, and verifies UIA.WAV before
# and after (it is never modified).
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
SRC_SD="$HERE/sd_card"
VOL="/Volumes/EOS_DIGITAL"
EJECT=0

while [ $# -gt 0 ]; do
    case "$1" in
        --eject) EJECT=1; shift ;;
        -*) echo "unknown option: $1" >&2; exit 2 ;;
        *)  VOL="$1"; shift ;;
    esac
done

[ -d "$VOL/ML/MODULES" ] || { echo "not an ML card: $VOL" >&2; exit 1; }
for f in "$SRC_SD/ML/MODULES/ogprobe.mo" "$SRC_SD/ML/MODULES/craw_rec.mo" \
         "$SRC_SD/autoexec.bin" "$SRC_SD/ML/MODULES/R8_150.sym"; do
    [ -f "$f" ] || { echo "missing $f (run build_r8_ml.sh)" >&2; exit 1; }
done
# the staged pair must match, otherwise every .mo silently fails to load on camera
cmp -s "$SRC_SD/autoexec.bin" "$HERE/ml_build_r8_150/platform/R8.150/build/autoexec.bin" \
    || { echo "staged autoexec.bin is not the current build" >&2; exit 1; }
cmp -s "$SRC_SD/ML/MODULES/R8_150.sym" "$HERE/ml_build_r8_150/platform/R8.150/build/R8_150.sym" \
    || { echo "staged R8_150.sym does not match the staged autoexec" >&2; exit 1; }

UIA="$VOL/ML/SOUNDS/UIA.WAV"
UIA_BEFORE=""
[ -f "$UIA" ] && UIA_BEFORE="$(shasum "$UIA" | awk '{print $1}')"

echo "== preparing $VOL for a C-RAW / CRX session =="
cp -f "$SRC_SD/autoexec.bin"                  "$VOL/autoexec.bin"
cp -f "$SRC_SD/ML/MODULES/R8_150.sym"         "$VOL/ML/MODULES/R8_150.sym"
cp -f "$SRC_SD/ML/MODULES/"*.mo               "$VOL/ML/MODULES/"

mkdir -p "$VOL/ML/SETTINGS" "$VOL/ML/LOGS"
rm -f "$VOL/ML/SETTINGS/"*.en
: > "$VOL/ML/SETTINGS/ogprobe.en"
: > "$VOL/ML/SETTINGS/craw_rec.en"

# SAFE reuse mode: never call Canon's CRaw code, only read what Canon built.
cat > "$VOL/ML/SETTINGS/craw_rec.cfg" <<CFG
# C-RAW session: arm = 2 means "reuse Canon's ctx", never synthesize one.
#   arm = 0  off
#   arm = 2  read *(0x2BEC4) only (SAFE - this is what the session wants)
#   arm = 1  synthesize an object; measured to assert in Canon (do not use)
craw_rec.arm = 2
craw_rec.maxid = 3
craw_rec.ctxkb = 32
craw_rec.frames = 5
craw_rec.fps = 25
CFG

# clear old evidence so the new session is unambiguous; keep CRASH*.LOG on purpose
rm -f "$VOL/ML/LOGS/OGPROBE.LOG" "$VOL/ML/LOGS/CRAWREC.LOG" \
      "$VOL/ML/LOGS/CRAW_TEST.MLV" "$VOL/ML/LOGS/CRX_MLV_T.MLV" \
      "$VOL/ML/MODULES/LOADING.LCK"
# EVERY *.RUN hook, not a hardcoded list: a stale hook would auto-run at boot and
# contaminate a session that must collect data at chosen moments.
rm -f "$VOL/ML/SETTINGS/"*.RUN

dot_clean -m "$VOL/ML" 2>/dev/null || true
sync

cmp -s "$SRC_SD/autoexec.bin"             "$VOL/autoexec.bin"            || { echo "autoexec.bin mismatch" >&2; exit 1; }
cmp -s "$SRC_SD/ML/MODULES/ogprobe.mo"    "$VOL/ML/MODULES/ogprobe.mo"   || { echo "ogprobe.mo mismatch" >&2; exit 1; }
cmp -s "$SRC_SD/ML/MODULES/craw_rec.mo"   "$VOL/ML/MODULES/craw_rec.mo"  || { echo "craw_rec.mo mismatch" >&2; exit 1; }

if [ -n "$UIA_BEFORE" ]; then
    UIA_AFTER="$(shasum "$UIA" | awk '{print $1}')"
    [ "$UIA_BEFORE" = "$UIA_AFTER" ] || { echo "UIA.WAV changed!" >&2; exit 1; }
    echo "UIA.WAV untouched ($UIA_AFTER)"
fi

echo "enabled : $(ls "$VOL/ML/SETTINGS/"*.en | xargs -n1 basename | tr '\n' ' ')"
echo "craw_rec.cfg:"; grep -E '^craw_rec\.' "$VOL/ML/SETTINGS/craw_rec.cfg" | sed 's/^/  /'
echo
echo "ON CAMERA (3-point measurement, read-only):"
echo "  A. Movie LiveView (4K 25p), no still photo yet"
echo "     ML -> Debug -> CRX ctx snapshot        <- point (a)"
echo "  B. Take ONE still photo (this makes Canon build the CRaw ctx)"
echo "     ML -> Debug -> CRX ctx snapshot        <- point (b)"
echo "  C. Back to Movie LiveView"
echo "     ML -> Debug -> CRX ctx snapshot        <- point (c)"
echo "     (also useful once: Debug -> CRX probe)"
echo "  bring the card back and read ML/LOGS/OGPROBE.LOG"
echo "  expected: (a) ctx ABSENT, (b) ctx present, (c) the answer that decides"
echo "            whether the reuse bring-up can work in movie mode"

if [ "$EJECT" = "1" ]; then
    diskutil eject "$VOL" >/dev/null && echo "ejected $VOL"
fi
