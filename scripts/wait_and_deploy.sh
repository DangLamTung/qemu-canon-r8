#!/bin/bash
# Wait for the EOS_DIGITAL card to appear, deploy the current build, and report.
#
# Written for the situation where the card keeps being unplugged between rounds:
# instead of a human telling an agent "card is in", this watches for the mount,
# deploys once, verifies byte-for-byte, and exits. It never ejects the card, and
# it never touches UIA.WAV / CROPMKS.
#
#   ./scripts/wait_and_deploy.sh            # wait up to 45 min
#   ./scripts/wait_and_deploy.sh 600        # wait up to 10 min
set -uo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
VOL="${R8_CARD:-/Volumes/EOS_DIGITAL}"
LIMIT="${1:-2700}"
OUT="$HERE/analysis/card_deploy_result.txt"

say() { printf '%s %s\n' "$(date '+%H:%M:%S')" "$*" | tee -a "$OUT"; }

: > "$OUT"
say "watching for $VOL (up to ${LIMIT}s)"

waited=0
while [ ! -d "$VOL/ML/MODULES" ]; do
    if [ "$waited" -ge "$LIMIT" ]; then
        say "TIMEOUT: $VOL never appeared (no card / reader problem)"
        exit 1
    fi
    sleep 5
    waited=$((waited + 5))
done
say "card detected after ${waited}s"

UIA="$VOL/ML/SOUNDS/UIA.WAV"
uia_before=""
[ -f "$UIA" ] && uia_before="$(shasum "$UIA" | awk '{print $1}')"

say "copying core + symbols + modules + startup sound"
cp -f "$HERE/build_R8_150_menu/autoexec.bin" "$VOL/autoexec.bin" || { say "FAILED: autoexec.bin"; exit 1; }
cp -f "$HERE/sd_card/ML/MODULES/R8_150.sym" "$VOL/ML/MODULES/R8_150.sym" || { say "FAILED: sym"; exit 1; }
cp -f "$HERE"/sd_card/ML/MODULES/*.mo "$VOL/ML/MODULES/" || { say "FAILED: modules"; exit 1; }
[ -f "$HERE/sd_card/ML/SOUNDS/STARTUP.WAV" ] && \
    cp -f "$HERE/sd_card/ML/SOUNDS/STARTUP.WAV" "$VOL/ML/SOUNDS/STARTUP.WAV"

mkdir -p "$VOL/ML/SETTINGS" "$VOL/ML/LOGS"
for m in fsgui xpan_mmu audiose batt_v; do : > "$VOL/ML/SETTINGS/${m}.en"; done
rm -f "$VOL/ML/SETTINGS/fspost.en" "$VOL/ML/SETTINGS/ogate.en" "$VOL/ML/SETTINGS/ogprobe.en" \
      "$VOL/ML/MODULES/LOADING.LCK" "$VOL/ML/LOGS/XPAN_MMU.LOG"

dot_clean -m "$VOL/ML" 2>/dev/null || true
sync

ok=1
cmp -s "$HERE/build_R8_150_menu/autoexec.bin" "$VOL/autoexec.bin" || { say "MISMATCH: autoexec.bin"; ok=0; }
cmp -s "$HERE/sd_card/ML/MODULES/xpan_mmu.mo" "$VOL/ML/MODULES/xpan_mmu.mo" || { say "MISMATCH: xpan_mmu.mo"; ok=0; }
cmp -s "$HERE/sd_card/ML/MODULES/audiose.mo"  "$VOL/ML/MODULES/audiose.mo"  || { say "MISMATCH: audiose.mo"; ok=0; }

if [ -n "$uia_before" ]; then
    uia_after="$(shasum "$UIA" | awk '{print $1}')"
    [ "$uia_before" = "$uia_after" ] || { say "ERROR: UIA.WAV changed - STOP"; exit 1; }
    say "UIA.WAV untouched"
fi

[ "$ok" = 1 ] || { say "DEPLOY FAILED verification"; exit 1; }
say "DEPLOYED OK; enabled: $(ls "$VOL/ML/SETTINGS/"*.en 2>/dev/null | xargs -n1 basename | tr '\n' ' ')"
say "on the camera: Film -> Native Aspect (MMU) -> 65:24 XPan"
say "then look at LiveView on the LCD and the EVF; if it did not change,"
say "set Film -> LiveView Native to 'Alt rows' and look again."
say "xpan.lv: 0 off | 1 Main rows (LCD 1/6, EVF 11/16, 21/26) | 2 Alt rows (4/14/24)"
exit 0
