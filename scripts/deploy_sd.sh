#!/bin/bash
# Deploy the current R8 build to the mounted SD card, verify every SHA-256, eject.
#
# Usage:
#   ./scripts/deploy_sd.sh                 # deploy, keep the card's module .en set
#   ./scripts/deploy_sd.sh --enable-all     # also enable every staged module
#   ./scripts/deploy_sd.sh --extra-writes   # also set prop.extra = 1 (wider prop writes)
#   ./scripts/deploy_sd.sh --probes       # auto-run the property probes at boot
#   ./scripts/deploy_sd.sh --no-eject
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
CARD=${CARD:-/Volumes/EOS_DIGITAL}
ML="$HERE/ml_build_r8_150"
export COPYFILE_DISABLE=1

ENABLE_ALL=0
EXTRA_WRITES=0
DO_EJECT=1
PROBES=0
for a in "$@"; do
    case "$a" in
        --enable-all)   ENABLE_ALL=1 ;;
        --extra-writes) EXTRA_WRITES=1 ;;
        --probes)       PROBES=1 ;;
        --no-eject)     DO_EJECT=0 ;;
        *) echo "[FAIL] unknown option: $a" >&2; exit 1 ;;
    esac
done

[ -d "$CARD" ] || { echo "[FAIL] SD card not mounted at $CARD" >&2; exit 1; }
[ -f "$HERE/build_R8_150_menu/autoexec.bin" ] || { echo "[FAIL] build first: ./scripts/build_r8_ml.sh" >&2; exit 1; }

UIA_BEFORE="unknown"
[ -f "$CARD/ML/SOUNDS/UIA.WAV" ] && UIA_BEFORE=$(shasum -a 256 "$CARD/ML/SOUNDS/UIA.WAV" | cut -d' ' -f1)

echo "=== [1/4] copy autoexec.bin + modules ==="
rm -f "$CARD/ML/MODULES/LOADING.LCK" "$CARD/._autoexec.bin" "$CARD/autoexec.bin" 2>/dev/null || true
cp -f "$HERE/build_R8_150_menu/autoexec.bin" "$CARD/autoexec.bin"
cp -f "$HERE/sd_card/ML/MODULES/R8_150.sym" "$CARD/ML/MODULES/R8_150.sym"
for mo in "$HERE"/sd_card/ML/MODULES/*.mo; do
    cp -f "$mo" "$CARD/ML/MODULES/$(basename "$mo")"
done
dot_clean -m "$CARD/ML" 2>/dev/null || true
rm -f "$CARD/._autoexec.bin"

echo "=== [2/4] module enable flags ==="
if [ "$ENABLE_ALL" = 1 ]; then
    for mo in "$HERE"/sd_card/ML/MODULES/*.mo; do
        n=$(basename "$mo" .mo); : > "$CARD/ML/SETTINGS/$n.en"
    done
    echo "  enabled every staged module"
fi
if [ "$EXTRA_WRITES" = 1 ]; then
    mkdir -p "$CARD/ML/SETTINGS"
    # Reuse whatever name the camera itself created (it writes "magic.cfg" on R8;
    # a case-sensitive volume would otherwise end up with two config files).
    CFG=""
    for cand in "$CARD/ML/SETTINGS/magic.cfg" "$CARD/ML/SETTINGS/MAGIC.CFG"; do
        [ -f "$cand" ] && CFG="$cand" && break
    done
    [ -n "$CFG" ] || CFG="$CARD/ML/SETTINGS/magic.cfg"
    grep -vE '^prop\.(extra|mode)' "$CFG" > /tmp/magic.cfg.dep 2>/dev/null || true
    { cat /tmp/magic.cfg.dep 2>/dev/null; echo 'prop.mode = 2'; } > "$CFG"
    echo "  prop.mode = 2 written to $(basename "$CFG") (base + extra write set)"
fi

if [ "$PROBES" = 1 ]; then
    rm -f "$CARD/ML/SETTINGS/PROPLEN.RUN" "$CARD/ML/SETTINGS/PROPPROBE.RUN" "$CARD/ML/SETTINGS/PROPDRY.RUN"
    : > "$CARD/ML/SETTINGS/ogprobe.en"
    rm -f "$CARD/ML/LOGS/OGPROBE.LOG"
    echo "  ogprobe enabled, old log removed (run probes from ML menu: Debug -> Prop length table / Prop write test)"
fi

find "$CARD/ML" -name "._*" -delete 2>/dev/null || true
echo "=== [3/4] verify SHA-256 ==="
fail=0
a=$(shasum -a 256 "$HERE/build_R8_150_menu/autoexec.bin" | cut -d' ' -f1)
b=$(shasum -a 256 "$CARD/autoexec.bin" | cut -d' ' -f1)
if [ "$a" = "$b" ]; then
    echo "  autoexec.bin OK ${a:0:12}... ($(stat -f '%z' "$CARD/autoexec.bin") bytes)"
else
    echo "  autoexec.bin FAIL"; fail=1
fi
for mo in "$HERE"/sd_card/ML/MODULES/*.mo; do
    n=$(basename "$mo")
    a=$(shasum -a 256 "$mo" | cut -d' ' -f1)
    b=$(shasum -a 256 "$CARD/ML/MODULES/$n" 2>/dev/null | cut -d' ' -f1 || echo missing)
    if [ "$a" != "$b" ]; then echo "  $n FAIL"; fail=1; fi
done
[ "$fail" = 0 ] && echo "  all module hashes match"
if [ -f "$CARD/ML/SOUNDS/UIA.WAV" ]; then
    UIA_AFTER=$(shasum -a 256 "$CARD/ML/SOUNDS/UIA.WAV" | cut -d' ' -f1)
    [ "$UIA_BEFORE" = "$UIA_AFTER" ] && echo "  UIA.WAV untouched" || { echo "  UIA.WAV CHANGED!"; fail=1; }
fi
[ "$fail" = 0 ] || { echo "[FAIL] verification failed, card NOT ejected" >&2; exit 1; }

echo "=== [4/4] eject ==="
sync
if [ "$DO_EJECT" = 1 ]; then
    diskutil eject "$CARD"
else
    echo "  kept mounted (--no-eject)"
fi
echo "[PASS] deployed: $(stat -f '%z' "$HERE/build_R8_150_menu/autoexec.bin") bytes"
