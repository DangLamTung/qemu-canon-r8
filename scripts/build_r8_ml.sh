#!/usr/bin/env bash
# Synchronized Magic Lantern build for Canon EOS R8 (1.5.0).
#
# Builds the ML core (autoexec.bin + R8_150.sym) and the modules used by
# the QEMU regression suite from a SINGLE pass, then installs all artefacts so
# a .sym can never be newer than the .mo files that were compiled against it.
#
# `fsgui` (Film Sim GUI) ships with the card build, so it is rebuilt here too:
# it links against R8_150.sym and would silently go stale otherwise.

# Toolchain: ARM GNU 13.3 only (Homebrew 16.2 lacks newlib's stdint.h).
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
ML="$HERE/ml_build_r8_150"
PLATFORM="$ML/platform/R8.150"
TOOLCHAIN="/Users/tungdl/Documents/MagicLatern/toolchain/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin"
SHIM="/tmp/tcshim"

# --- Toolchain setup -------------------------------------------------------
if [ ! -x "$TOOLCHAIN/arm-none-eabi-gcc" ]; then
    echo "[FAIL] ARM GNU toolchain 13.3 not found at $TOOLCHAIN" >&2
    exit 1
fi

mkdir -p "$SHIM"
for t in readelf nm objdump objcopy strip ar; do
    printf '#!/bin/bash\nexec "%s/arm-none-eabi-%s" "$@"\n' "$TOOLCHAIN" "$t" > "$SHIM/$t"
    chmod +x "$SHIM/$t"
done
export PATH="$SHIM:$TOOLCHAIN:$PATH"
STAT_CMD='stat -f "%N: %z bytes"'

# Modules the regression suite loads (see sd_card/ML/MODULES).
MODULES=(
    "bench:bench"
    # crop_rec is intentionally NOT built for R8: it calls patch_hook_function(),
    # which lives in src/patch_cache.c behind #ifdef CONFIG_DIGIC_45. DIGIC X has no
    # cache lockdown, so the symbol does not exist and TCC refuses to load the module.
    "file_man:file_man"
    "silent:silent"
    "raw_video/mlv_lite:mlv_lite"
    "raw_video/mlv_play:mlv_play"
    "pic_view:pic_view"
    "bulb_nd:bulb_nd"
    "deflick:deflick"
    "lua:lua"
    "adv_int:adv_int"
    "ettr:ettr"
    "autoexpo:autoexpo"
    "fsgui:fsgui"
    "audiose:audiose"
    "xpan_mmu:xpan_mmu"
    "fspost:fspost"
    "ogprobe:ogprobe"
    "ogate:ogate"
    "lvlut:lvlut"
    "mvtest:mvtest"
    "batt_v:batt_v"
)

echo "=== [1/5] Building ML core (platform/R8.150) ==="
make -C "$PLATFORM" -j4 CROSS_COMPILE=arm-none-eabi- STAT_CMD="$STAT_CMD"

echo "=== [2/5] Building ${#MODULES[@]} modules ==="
for entry in "${MODULES[@]}"; do
    src="${entry%%:*}"
    name="${entry##*:}"
    echo "--- module: $src"
    # The generic pattern rule only exists for the stock ML_MODULES list, so for
    # our out-of-tree modules (ogate/ogprobe/lvlut) descend into the module dir
    # as well; otherwise a clean build would silently skip them.
    # Force a rebuild of THIS module: the pattern-rule make below is a no-op when
    # build/module_complete is newer than the sources, which used to hide compile
    # errors and ship a stale .mo (found round 17 when ogprobe failed to compile
    # yet the build still reported PASS).
    rm -f "$ML/modules/$src/build/module_complete"
    if ! make -C "$ML/modules/$src" CROSS_COMPILE=arm-none-eabi- STAT_CMD="$STAT_CMD" \
            > "$ML/modules/$src/build/build.log" 2>&1; then
        echo "[FAIL] module $src failed to build:" >&2
        tail -20 "$ML/modules/$src/build/build.log" >&2
        exit 1
    fi
    if ! make -C "$ML/modules" CROSS_COMPILE=arm-none-eabi- STAT_CMD="$STAT_CMD" \
            "$src/build/module_complete" >> "$ML/modules/$src/build/build.log" 2>&1; then
        echo "[FAIL] module $src failed at the module_complete step:" >&2
        tail -20 "$ML/modules/$src/build/build.log" >&2
        exit 1
    fi
done

# --- Sanity: every artefact must exist before we copy anything -------------
CORE_BIN="$PLATFORM/build/autoexec.bin"
CORE_SYM="$PLATFORM/build/R8_150.sym"
for f in "$CORE_BIN" "$CORE_SYM"; do
    if [ ! -f "$f" ]; then
        echo "[FAIL] Missing build output: $f" >&2
        exit 1
    fi
done
for entry in "${MODULES[@]}"; do
    src="${entry%%:*}"
    name="${entry##*:}"
    if [ ! -f "$ML/modules/$src/build/$name.mo" ]; then
        echo "[FAIL] Missing module output: $ML/modules/$src/build/$name.mo" >&2
        exit 1
    fi
done

echo "=== [3/5] Installing artefacts (single synchronized set) ==="
mkdir -p "$HERE/build_R8_150_menu" "$HERE/sd_card/ML/MODULES"
cp -f "$CORE_BIN" "$HERE/build_R8_150_menu/autoexec.bin"
# The QEMU harness boots build_R8_150_menu/autoexec.bin with the .sym next to it
# (scripts/test_og_modules.sh copies it). Keeping only the sd_card copy up to date
# silently desynced the pair, and every module then failed to load with no assert.
cp -f "$CORE_SYM" "$HERE/build_R8_150_menu/R8_150.sym"
# sd_card/autoexec.bin is what the card-preparation scripts copy to the camera;
# it was left stale by earlier script versions, which made prepare_craw_card.sh
# refuse a card that was actually fine (and would have shipped an old core).
cp -f "$CORE_BIN" "$HERE/sd_card/autoexec.bin"
cp -f "$CORE_SYM" "$HERE/sd_card/ML/MODULES/R8_150.sym"
for entry in "${MODULES[@]}"; do
    src="${entry%%:*}"
    name="${entry##*:}"
    cp -f "$ML/modules/$src/build/$name.mo" "$HERE/sd_card/ML/MODULES/$name.mo"
done

# Any stray A/B binary from an earlier experiment must not linger.
rm -f "$HERE/build_R8_150_menu/autoexec_AB.bin"

echo "=== [4/5] Installed artefacts ==="
ls -l "$HERE/build_R8_150_menu/autoexec.bin" \
      "$HERE/sd_card/ML/MODULES/R8_150.sym" \
      "$HERE/sd_card/ML/MODULES/bench.mo" \
      "$HERE/sd_card/ML/MODULES/file_man.mo" \
      "$HERE/sd_card/ML/MODULES/mlv_lite.mo" \
      "$HERE/sd_card/ML/MODULES/silent.mo"

echo "=== [4b/5] Property-id lint (whitelist must be R8-valid) ==="
if ! python3 "$(dirname "$0")/lint_prop_ids.py"; then
    echo "[FAIL] property_whitelist.h uses an id that is not valid on R8" >&2
    exit 1
fi

echo "=== [4b/5] Verify staged pairs ==="
cmp -s "$HERE/build_R8_150_menu/autoexec.bin" "$CORE_BIN" \
    || { echo "[FAIL] build_R8_150_menu/autoexec.bin is not the current build" >&2; exit 1; }
cmp -s "$HERE/build_R8_150_menu/R8_150.sym" "$CORE_SYM" \
    || { echo "[FAIL] build_R8_150_menu/R8_150.sym does not match the staged autoexec" >&2; exit 1; }
cmp -s "$HERE/sd_card/ML/MODULES/R8_150.sym" "$CORE_SYM" \
    || { echo "[FAIL] sd_card R8_150.sym does not match the staged autoexec" >&2; exit 1; }
cmp -s "$HERE/sd_card/autoexec.bin" "$CORE_BIN" \
    || { echo "[FAIL] sd_card/autoexec.bin is not the current build" >&2; exit 1; }
echo "[ok] autoexec.bin + R8_150.sym are the same build in both locations"

echo "=== [5/5] ROM boot audit (must stay 24/24) ==="
AUDIT_LOG="/tmp/r8_build_ml_audit.log"
if ! python3 "$HERE/scripts/audit_r8_150_rom.py" >"$AUDIT_LOG" 2>&1; then
    cat "$AUDIT_LOG"
    echo "[FAIL] boot audit reported an error" >&2
    exit 1
fi
OK_CNT="$(grep -c '^\[OK\]' "$AUDIT_LOG" || true)"
echo "[audit] checks OK=$OK_CNT"
if [ "$OK_CNT" -ne 24 ]; then
    grep -v '^\[OK\]' "$AUDIT_LOG" || true
    echo "[FAIL] boot audit expected 24 checks, got $OK_CNT" >&2
    exit 1
fi

echo "[PASS] build_r8_ml.sh: core + ${#MODULES[@]} modules installed, audit 24/24"
