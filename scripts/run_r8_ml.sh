#!/bin/bash
# Chay firmware R8 + Magic Lantern (autoexec_new.bin), xuat framebuffer ra PNG.
#
#   ./scripts/run_r8_ml.sh
#
# Sau khi QEMU thoat (Ctrl+C), anh duoc ghi ra:
#   analysis/frame_ml.ppm  +  analysis/frame_ml_run.png
#
# Bien moi truong:
#   R8_ML_BIN      duong dan autoexec.bin (mac dinh build_R8_150_helloworld/autoexec_new.bin)
#   R8_DISPLAY     vnc (mac dinh) | cocoa | none
#   R8_ML_TIMEOUT  so giay tu dong dung (mac dinh 0 = chay den khi Ctrl+C)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="$ROOT/qemu-eos-master/build/qemu-system-arm"
FLASH="$ROOT/qemu_model/flash"
OUT="$ROOT/analysis"
ML="${R8_ML_BIN:-$ROOT/build_R8_150_helloworld/autoexec_new.bin}"

if [ ! -x "$QEMU" ]; then
    echo "Chua build QEMU: $QEMU" >&2
    echo "Chay: ./scripts/bootstrap_macos.sh" >&2
    exit 1
fi
if [ ! -f "$ML" ]; then
    echo "Khong thay ML binary: $ML" >&2
    exit 1
fi
# QEMU chay sau khi cd sang $FLASH, nen phai tuyet doi hoa duong dan ML.
ML="$(cd "$(dirname "$ML")" && pwd)/$(basename "$ML")"
for f in gang100.bin gang200.bin; do
    if [ ! -f "$FLASH/$f" ]; then
        echo "THIEU FIRMWARE: $FLASH/$f (xem scripts/run_r8.sh)" >&2
        exit 2
    fi
done

DISPLAY_MODE="${R8_DISPLAY:-vnc}"
case "$DISPLAY_MODE" in
    vnc)   DISPLAY_ARGS=(-display none -vnc 127.0.0.1:99) ;;
    cocoa) DISPLAY_ARGS=(-display cocoa) ;;
    gtk|sdl) DISPLAY_ARGS=(-display "$DISPLAY_MODE") ;;
    none)  DISPLAY_ARGS=(-display none) ;;
    *)     echo "R8_DISPLAY khong hop le: $DISPLAY_MODE (vnc|cocoa|none)" >&2; exit 1 ;;
esac

cd "$FLASH"
mkdir -p "$OUT"
rm -f "$OUT/frame_ml.ppm" "$OUT/idx_raw.bin"

export R8_FIO_EMU=1
export R8_FONTS_REAL=1
export R8_STUB_FONTS="${R8_STUB_FONTS:-1}"
export R8_STUB_DBG="${R8_STUB_DBG:-1}"
export R8_SEED_XCM="${R8_SEED_XCM:-1}"
export R8_IDXFB=1
export R8_DUMPFB=1
export R8_FB_STRIDE_WORDS="${R8_FB_STRIDE_WORDS:-900}"
export R8_HWTIMER="${R8_HWTIMER:-1}"
export R8_INTC_TICK="${R8_INTC_TICK:-32}"
export R8_INTC_TICK_MS="${R8_INTC_TICK_MS:-10}"
export R8_A000_ID="${R8_A000_ID:-27}"
export R8_MEMIF_MASK="${R8_MEMIF_MASK:-1}"
export R8_ML_BIN="$ML"
export R8_OUT_DIR="$OUT"

echo "[run_r8_ml] ml    = $ML"
echo "[run_r8_ml] out   = $OUT/frame_ml.ppm"

TIMEOUT="${R8_ML_TIMEOUT:-0}"
if [ "$TIMEOUT" -gt 0 ]; then
    "$QEMU" -L "$ROOT/qemu-eos-master/pc-bios" -L "$FLASH" -M canon-r8 -m 1G "${DISPLAY_ARGS[@]}" "$@" &
    QPID=$!
    ( sleep "$TIMEOUT"; kill "$QPID" 2>/dev/null ) &
    WPID=$!
    wait "$QPID" || true
    kill "$WPID" 2>/dev/null || true
else
    "$QEMU" -L "$ROOT/qemu-eos-master/pc-bios" -L "$FLASH" -M canon-r8 -m 1G "${DISPLAY_ARGS[@]}" "$@" || true
fi

if [ -f "$OUT/frame_ml.ppm" ]; then
    python3 - "$OUT/frame_ml.ppm" "$OUT/frame_ml_run.png" <<'PY'
import sys
from PIL import Image
src, dst = sys.argv[1], sys.argv[2]
Image.open(src).save(dst)
print(f"[run_r8_ml] da ghi {dst}")
PY
else
    echo "[run_r8_ml] khong co frame_ml.ppm — kiem tra log QEMU phia tren" >&2
fi
