#!/bin/bash
# Chay boot R8 + boot-sequencer voi CameraConductor gia.
# Ket qua hien tai: 3 stage dau cua firmware (0xE02FD982, 0xE02FD736, 0xE02FD9E4)
# chay sach, khong assert/panic.
#
# Cach dung: ./scripts/run_r8_seq.sh [so_giay]
set -u

cd "$(dirname "$0")/.." || exit 1
SECS=${1:-8}

cd qemu_model/flash || exit 1

R8_BOOTREASON=1 \
R8_SKIP_AKASHI=1 \
R8_CALL_INIT_END=1 \
R8_INITEND_STUB=../../analysis/boot_seq_3stage_stub.bin \
R8_STUB_FONTS=1 \
R8_STUB_DBG=1 \
R8_SEED_XCM=1 \
R8_HWTIMER=1 \
R8_INTC_TICK=32 \
R8_INTC_TICK_MS=10 \
R8_A000_ID=27 \
R8_MEMIF_MASK=1 \
../../qemu-eos-master/build/qemu-system-arm -M canon-r8 -m 1G -display none &
QPID=$!

sleep "$SECS"
kill $QPID 2>/dev/null || true
wait $QPID 2>/dev/null || true
