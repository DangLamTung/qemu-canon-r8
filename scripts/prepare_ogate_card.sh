#!/usr/bin/env bash
# Prepare an SD card for one Open Gate probing session.
#
# The point is to remove variables: only ogate and ogprobe are enabled, the
# open-gate height is pinned to 3840x2560 (the sensor's native 3:2), and every
# old log/crash file is cleared so the next session's evidence is unambiguous.
#
# Everything else (fsgui, xpan_mmu, audiose, batt_v, mlv_lite) is left on the
# card but DISABLED, so it cannot be loaded by accident and cannot interfere.
#
#   ./scripts/prepare_ogate_card.sh                 # /Volumes/EOS_DIGITAL
#   ./scripts/prepare_ogate_card.sh /path/to/card
#   ./scripts/prepare_ogate_card.sh --eject         # also eject when done
#   ./scripts/prepare_ogate_card.sh --apply         # REC test: keep all 5 patches applied
#   ./scripts/prepare_ogate_card.sh --apply --level 61   # also bump H.264 level (patch #6)
#
# Modes:
#   (default)  probe session  -> no patch is applied; ogprobe collects baseline data
#   --apply    REC test       -> OGATE_APPLY.RUN applies EVERY verified group at
#                               boot and leaves them applied (ROM: pbidx, enccls,
#                               4K table, OutImageSize, PprchMvDevelop scaler,
#                               EncDrvWrapper S1/S2/S4/S5/S6; RAM: live sensor
#                               window + live 4K frame size, re-applied at 1 Hz
#                               and on every REC press). Read OGATE.LOG.
#   --level N  set ogate.lvl = N (0 = off, 51..62 = H.264 level idc). Needed only if
#              the encoder refuses 3840x2560 because it exceeds level 5.x MaxFS;
#              with --apply the boot hook then bumps the 15 4K-bitrate records too.
#
# Refuses to touch a card that does not look like an ML card, and verifies
# UIA.WAV before/after (it is never modified).
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
SRC_SD="$HERE/sd_card"
VOL="/Volumes/EOS_DIGITAL"
EJECT=0
APPLY=0
LEVEL=0
LEVEL_SET=0

while [ $# -gt 0 ]; do
    case "$1" in
        --eject) EJECT=1; shift ;;
        --apply) APPLY=1; shift ;;
        --level)
            [ $# -ge 2 ] || { echo "--level needs a value" >&2; exit 2; }
            LEVEL="$2"; LEVEL_SET=1; shift 2 ;;
        --level=*)
            LEVEL="${1#--level=}"; LEVEL_SET=1; shift ;;
        -*) echo "unknown option: $1" >&2; exit 2 ;;
        *)  VOL="$1"; shift ;;
    esac
done

[ -d "$VOL/ML/MODULES" ] || { echo "not an ML card: $VOL" >&2; exit 1; }
[ -f "$SRC_SD/ML/MODULES/ogate.mo" ]   || { echo "missing $SRC_SD/ML/MODULES/ogate.mo (run build_r8_ml.sh)" >&2; exit 1; }
[ -f "$SRC_SD/ML/MODULES/ogprobe.mo" ] || { echo "missing $SRC_SD/ML/MODULES/ogprobe.mo" >&2; exit 1; }
[ -f "$HERE/build_R8_150_menu/autoexec.bin" ] || { echo "missing autoexec.bin (run build_r8_ml.sh)" >&2; exit 1; }

if [ "$LEVEL_SET" = "1" ]; then
    case "$LEVEL" in
        0|51|52|60|61|62) ;;
        *) echo "--level must be 0, 51, 52, 60, 61 or 62 (got '$LEVEL')" >&2; exit 2 ;;
    esac
    if [ "$APPLY" != "1" ] && [ "$LEVEL" != "0" ]; then
        echo "note: --level without --apply only writes ogate.lvl; the boot hook that" >&2
        echo "      bumps the encoder records needs --apply (or the menu item)." >&2
    fi
fi

UIA="$VOL/ML/SOUNDS/UIA.WAV"
UIA_BEFORE=""
[ -f "$UIA" ] && UIA_BEFORE="$(shasum "$UIA" | awk '{print $1}')"

echo "== preparing $VOL for an Open Gate session =="
cp -f "$HERE/build_R8_150_menu/autoexec.bin" "$VOL/autoexec.bin"
cp -f "$SRC_SD/ML/MODULES/R8_150.sym"        "$VOL/ML/MODULES/R8_150.sym"
cp -f "$SRC_SD/ML/MODULES/"*.mo              "$VOL/ML/MODULES/"

# enable only the two probes
mkdir -p "$VOL/ML/SETTINGS" "$VOL/ML/LOGS"
rm -f "$VOL/ML/SETTINGS/"*.en
: > "$VOL/ML/SETTINGS/ogate.en"
: > "$VOL/ML/SETTINGS/ogprobe.en"

# pin the open-gate target and patch all seven 4K records by default
cat > "$VOL/ML/SETTINGS/ogate.cfg" <<CFG
# Open Gate session: 3840 wide at the sensor's native 3:2 => 2560 tall.
# ogate.rec = -1 patches all seven 3840x2160 records; set 7..13 to isolate one.
ogate.th = 2560
ogate.rec = -1
ogate.value = 5440
# Optional patch #6 (H.264 level). 0 = off. 61 = level 6.1, needed when
# 3840x2560 exceeds MaxFS 36864 of level 5.1/5.2.
ogate.lvl = $LEVEL
CFG

# clear old evidence so the new session is unambiguous
rm -f "$VOL/ML/LOGS/OGATE.LOG" "$VOL/ML/LOGS/OGPROBE.LOG" \
      "$VOL/ML/LOGS/XPAN_MMU.LOG" "$VOL/ML/MODULES/LOADING.LCK"
# keep CRASH*.LOG: they are the record of earlier sessions and are harmless
# Remove EVERY *.RUN hook, not a hardcoded list: a stale hook from an earlier
# build (OGATE_ALL.RUN, OGATE_SENWIN.RUN, OGATE_IMGSZ.RUN, OGATE_PBIDX.RUN,
# OGATE_ENCCLS.RUN, ...) would auto-apply patches at boot and silently
# contaminate a session that is supposed to collect UNPATCHED data.
rm -f "$VOL/ML/SETTINGS/"*.RUN

# The RAM groups (live sensor window / live 4K frame size) can only be verified by
# reading the live copies, which needs the probe's opt-in RAM scan. It is read-only
# (it only reads), so it is safe to leave on for every session.
if [ -f "$VOL/ML/MODULES/ogprobe.mo" ]; then
    : > "$VOL/ML/SETTINGS/OGPROBE_SCAN.RUN"
fi

if [ "$APPLY" = "1" ]; then
    # REC test session: apply every verified patch group at boot and keep them applied.
    : > "$VOL/ML/SETTINGS/OGATE_APPLY.RUN"
fi

dot_clean -m "$VOL/ML" 2>/dev/null || true
sync

cmp -s "$HERE/build_R8_150_menu/autoexec.bin" "$VOL/autoexec.bin" \
    || { echo "autoexec.bin mismatch after copy" >&2; exit 1; }
cmp -s "$SRC_SD/ML/MODULES/ogate.mo" "$VOL/ML/MODULES/ogate.mo" \
    || { echo "ogate.mo mismatch after copy" >&2; exit 1; }

if [ -n "$UIA_BEFORE" ]; then
    UIA_AFTER="$(shasum "$UIA" | awk '{print $1}')"
    [ "$UIA_BEFORE" = "$UIA_AFTER" ] || { echo "UIA.WAV changed!" >&2; exit 1; }
    echo "UIA.WAV untouched ($UIA_AFTER)"
fi

echo "enabled : $(ls "$VOL/ML/SETTINGS/"*.en | xargs -n1 basename | tr '\n' ' ')"
echo "mode    : $([ "$APPLY" = "1" ] && echo 'REC TEST (OGATE_APPLY.RUN: all ROM+RAM groups stay applied)' || echo 'PROBE (no patch applied)')"
echo "enclevel: ogate.lvl=$LEVEL $([ "$LEVEL" != "0" ] && echo '(patch #6 WILL bump 15 4K-bitrate records)' || echo '(patch #6 off)')"
echo "ogate.cfg:"; grep -E '^ogate\.' "$VOL/ML/SETTINGS/ogate.cfg" | sed 's/^/  /' 
echo
echo "ON CAMERA:"
if [ "$APPLY" = "1" ]; then
    echo "  1. Movie mode, pick 4K-U 25.00P (or 29.97P / 23.98P)"
    echo "  2. ML -> Movie -> Open Gate : status should read ON (3840x2560)"
    echo "     (if it says OFF/PARTIAL, press Enable Open Gate (4K 3:2))"
    echo "  3. REC 5-10 s, stop. If it fails with Err 70, press"
    echo "     Open Gate -> Encoder level 6.1 (Err70) and REC again"
    echo "  4. ML -> Movie -> Open Gate -> Verify patches (log)  <- do this AFTER the REC"
else
    echo "  Debug -> OG probe dump  (photo LV 3:2, then 4K 25p, 29.97p, 23.98p)"
fi
echo "  bring the card back; then:"
echo "    ./scripts/analyze_ogprobe_log.py analysis/OGPROBE_R8_REAL_RUN<N>.LOG"
echo "    ffprobe -v error -select_streams v:0 -show_entries \\"
echo "      stream=width,height,level,bit_rate -of default=nw=1 DCIM/100CANON/MVI_XXXX.MP4"

if [ "$EJECT" = "1" ]; then
    diskutil eject "$VOL" >/dev/null && echo "ejected $VOL"
fi
