#!/usr/bin/env bash
# Chay R8 1.5.0 voi chuoi boot "sau":
#   R8_FORCE_R5=1     -> bo qua kiem tra StartupReason (0xE01047F6), r5=1
#   R8_SKIP_AKASHI=1  -> thoat vong quet "akashimorino" trong TaskMain
#
# Dung: ./scripts/run_r8_deep.sh [so_giay]
#   - co tham so: tu tat sau N giay
#   - khong tham so: chay foreground (Ctrl-C de dung)
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SECS="${1:-0}"
QEMU="$ROOT/qemu-eos-master/build/qemu-system-arm"

cd "$ROOT/qemu_model/flash"

export R8_FORCE_R5=1
export R8_SKIP_AKASHI=1
export R8_STUB_FONTS=1
export R8_STUB_DBG=1
export R8_SEED_XCM=1
export R8_HWTIMER=1
export R8_INTC_TICK=32
export R8_INTC_TICK_MS=10
export R8_A000_ID=27
export R8_MEMIF_MASK=1

if [ "$SECS" -gt 0 ]; then
    "$QEMU" -M canon-r8 -m 1G -display none &
    pid=$!
    sleep "$SECS"
    kill "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
else
    exec "$QEMU" -M canon-r8 -m 1G -display none
fi
