#!/bin/bash
# Chay firmware Canon EOS R8 1.5.0 tren QEMU (-M canon-r8), macOS/Linux.
#
#   ./scripts/run_r8.sh                  # boot firmware, xem qua VNC localhost:5999
#   R8_DISPLAY=cocoa ./scripts/run_r8.sh # cua so Cocoa truc tiep
#   R8_DISPLAY=none  ./scripts/run_r8.sh # headless, chi xem log
#
# Tham so them duoc chuyen thang cho qemu-system-arm, vi du:
#   ./scripts/run_r8.sh -singlestep -d unimp,guest_errors -D /tmp/r8.log
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="$ROOT/qemu-eos-master/build/qemu-system-arm"
FLASH="$ROOT/qemu_model/flash"

if [ ! -x "$QEMU" ]; then
    echo "Chua build QEMU: $QEMU" >&2
    echo "Chay: ./scripts/bootstrap_macos.sh" >&2
    exit 1
fi

missing=0
for f in gang100.bin gang200.bin; do
    if [ ! -f "$FLASH/$f" ]; then
        echo "THIEU FIRMWARE: $FLASH/$f" >&2
        missing=1
    fi
done
if [ "$missing" = 1 ]; then
    cat >&2 <<'EOF'

Firmware Canon khong nam trong repo (ban quyen). Can 2 file dump tu may anh:
  qemu_model/flash/gang100.bin   64 MB  (ROM0, map @ 0xE0000000)
  qemu_model/flash/gang200.bin   32 MB  (ROM1, map @ 0xF0000000)

Xem qemu_model/README.md va qemu_model/prepare_flash.ps1 de biet cach chuan bi.
EOF
    exit 2
fi

DISPLAY_MODE="${R8_DISPLAY:-vnc}"
case "$DISPLAY_MODE" in
    vnc)   DISPLAY_ARGS=(-display none -vnc 127.0.0.1:99) ;;
    cocoa) DISPLAY_ARGS=(-display cocoa) ;;
    gtk|sdl) DISPLAY_ARGS=(-display "$DISPLAY_MODE") ;;
    none)  DISPLAY_ARGS=(-display none) ;;
    *)     echo "R8_DISPLAY khong hop le: $DISPLAY_MODE (vnc|cocoa|none)" >&2; exit 1 ;;
esac

cd "$FLASH"

# Mac dinh giong BUILD.md muc 4 (boot co ban).
export R8_STUB_FONTS="${R8_STUB_FONTS:-1}"
export R8_STUB_DBG="${R8_STUB_DBG:-1}"
export R8_SEED_XCM="${R8_SEED_XCM:-1}"
export R8_HWTIMER="${R8_HWTIMER:-1}"
export R8_INTC_TICK="${R8_INTC_TICK:-32}"
export R8_INTC_TICK_MS="${R8_INTC_TICK_MS:-10}"
export R8_A000_ID="${R8_A000_ID:-27}"
export R8_MEMIF_MASK="${R8_MEMIF_MASK:-1}"

echo "[run_r8] qemu   = $QEMU"
echo "[run_r8] flash  = $FLASH"
echo "[run_r8] man hinh = $DISPLAY_MODE"

exec "$QEMU" -L "$ROOT/qemu-eos-master/pc-bios" -L "$FLASH" -M canon-r8 -m 1G "${DISPLAY_ARGS[@]}" "$@"
