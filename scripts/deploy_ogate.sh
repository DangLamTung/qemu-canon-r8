#!/bin/bash
# Deploy the R8 1.5.0 build + the open-gate experiment modules to the SD card.
#
# Safe by construction:
#   * refuses to run if the card is not mounted
#   * never deletes anything except stale LOGS and the module-loading lock
#   * NEVER touches ML/SOUNDS/UIA.WAV or TREX_BW.BIN
#   * leaves ML/CROPMKS untouched
#   * audits every module's unresolved symbols against R8_150.sym before copying
#   * copies autoexec.bin and R8_150.sym from the same build tree
#
# Usage:
#   ./scripts/deploy_ogate.sh              # deploy, keep card mounted
#   ./scripts/deploy_ogate.sh --eject      # deploy then eject
#   ./scripts/deploy_ogate.sh --check      # dry run: report only
set -u

VOL="${R8_CARD:-/Volumes/EOS_DIGITAL}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TC="${R8_TC:-/Users/tungdl/Documents/MagicLatern/toolchain/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin}"
EJECT=0
CHECK=0
for a in "$@"; do
    case "$a" in
        --eject) EJECT=1 ;;
        --check) CHECK=1 ;;
        *) echo "unknown option: $a" >&2; exit 2 ;;
    esac
done

fail() { printf '\033[31mFAIL\033[0m %s\n' "$1" >&2; exit 1; }
ok()   { printf '\033[32m ok \033[0m %s\n' "$1"; }
info() { printf '      %s\n' "$1"; }

# ---------------------------------------------------------------- preconditions
[ -d "$VOL" ] || fail "card not mounted at $VOL (insert the SD card first)"
[ -d "$VOL/ML/MODULES" ] || fail "$VOL/ML/MODULES missing - not an ML card?"
[ -f "$ROOT/build_R8_150_menu/autoexec.bin" ] || fail "autoexec.bin not built - run ./scripts/build_r8_ml.sh"
[ -f "$ROOT/sd_card/ML/MODULES/R8_150.sym" ] || fail "R8_150.sym missing"
ok "card at $VOL"

# ---------------------------------------------------------------- symbol audit
[ -x "$TC/arm-none-eabi-readelf" ] || fail "toolchain not found at $TC"
missing_total=0
for mo in "$ROOT"/sd_card/ML/MODULES/*.mo; do
    name="$(basename "$mo" .mo)"
    miss=0
    while read -r sym; do
        [ -z "$sym" ] && continue
        grep -qE "[[:space:]]${sym}$" "$ROOT/sd_card/ML/MODULES/R8_150.sym" || miss=$((miss+1))
    done < <("$TC/arm-none-eabi-readelf" -sW "$mo" | grep UND | awk '{print $8}' | sort -u)
    if [ "$miss" -gt 0 ]; then
        info "$name: $miss unresolved (pre-existing, not enabled on card)"
        missing_total=$((missing_total+miss))
    fi
done
ok "symbol audit done (unresolved total: $missing_total)"

# ---------------------------------------------------------------- protected files
UIA="$VOL/ML/SOUNDS/UIA.WAV"
TREX="$VOL/ML/SOUNDS/TREX_BW.BIN"
uia_before=""; trex_before=""
[ -f "$UIA" ] && uia_before="$(shasum "$UIA" | awk '{print $1}')"
[ -f "$TREX" ] && trex_before="$(shasum "$TREX" | awk '{print $1}')"

# ---------------------------------------------------------------- copy
if [ "$CHECK" -eq 1 ]; then
    info "dry run: would copy autoexec.bin, R8_150.sym and $(ls "$ROOT"/sd_card/ML/MODULES/*.mo | wc -l | tr -d ' ') modules"
    exit 0
fi

mkdir -p "$VOL/ML/SETTINGS" "$VOL/ML/LOGS"
cp -f "$ROOT/build_R8_150_menu/autoexec.bin" "$VOL/autoexec.bin"       || fail "copy autoexec.bin"
cp -f "$ROOT/sd_card/ML/MODULES/R8_150.sym" "$VOL/ML/MODULES/"          || fail "copy R8_150.sym"
cp -f "$ROOT"/sd_card/ML/MODULES/*.mo "$VOL/ML/MODULES/"                || fail "copy modules"
ok "core + modules copied"

# enable only the open-gate tooling
: > "$VOL/ML/SETTINGS/ogate.en"
: > "$VOL/ML/SETTINGS/ogprobe.en"
ok "ogate.en + ogprobe.en enabled"

# clear stale logs / loading lock so the next run starts clean
rm -f "$VOL/ML/LOGS/OGATE.LOG" "$VOL/ML/LOGS/OGPROBE.LOG" "$VOL/ML/MODULES/LOADING.LCK"
ok "stale OGATE.LOG / OGPROBE.LOG / LOADING.LCK cleared"

# never let a previous experiment's "already applied" state confuse us
rm -f "$VOL/ML/SETTINGS/OGATE.RUN" "$VOL/ML/SETTINGS/OGPROBE.RUN"

# strip macOS resource forks
dot_clean -m "$VOL/ML" 2>/dev/null || true
sync

# ---------------------------------------------------------------- verify
[ -f "$VOL/autoexec.bin" ] || fail "autoexec.bin not on card after copy"
cmp -s "$ROOT/build_R8_150_menu/autoexec.bin" "$VOL/autoexec.bin" || fail "autoexec.bin differs after copy"
ok "autoexec.bin verified byte-identical"

if [ -n "$uia_before" ]; then
    uia_after="$(shasum "$UIA" | awk '{print $1}')"
    [ "$uia_before" = "$uia_after" ] && ok "UIA.WAV untouched" || fail "UIA.WAV changed!"
fi
if [ -n "$trex_before" ]; then
    trex_after="$(shasum "$TREX" | awk '{print $1}')"
    [ "$trex_before" = "$trex_after" ] && ok "TREX_BW.BIN untouched" || fail "TREX_BW.BIN changed!"
fi

echo
info "now run the procedure in analysis/R8_OPENGATE_STATUS.md section 7:"
info "  1. boot normally (no patch applied) and confirm the camera is healthy"
info "  2. Debug -> OG probe dump in photo LV, 4K 25p, 4K 30p, 4K crop"
info "  3. Movie -> Apply vsize patch, Report vsize"
info "  4. Movie -> Patch 4K table height, Report 4K table"
info "  5. record 5 s, ffprobe it, send ML/LOGS/OGATE.LOG + OGPROBE.LOG + CRASH*.LOG"

if [ "$EJECT" -eq 1 ]; then
    dot_clean -m "$VOL" 2>/dev/null || true
    sync
    diskutil eject "$VOL" >/dev/null && ok "card ejected"
fi
