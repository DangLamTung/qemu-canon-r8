#!/bin/bash
# Chuan bi flash image cho QEMU tren macOS/Linux (thay cho prepare_flash.ps1).
#
#   ./scripts/prepare_flash.sh ~/Downloads/R8_ICU_ROM0_XXXX.bin \
#                              ~/Downloads/R8_ICU_ROM1_XXXX.bin
#
# hoac neu da co san gang100.bin / gang200.bin:
#   ./scripts/prepare_flash.sh --copy <gang100.bin> <gang200.bin>
#
# Ket qua:
#   qemu_model/flash/gang100.bin   64 MB  (ROM0 @ 0xE0000000)
#   qemu_model/flash/gang200.bin   32 MB  (ROM1 @ 0xF0000000)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/qemu_model/flash"
mkdir -p "$OUT"

if [ "${1:-}" = "--copy" ]; then
    shift
fi
if [ $# -ne 2 ]; then
    sed -n '2,12p' "$0"
    exit 1
fi

src0="$1"
src1="$2"
[ -f "$src0" ] || { echo "Khong thay $src0" >&2; exit 1; }
[ -f "$src1" ] || { echo "Khong thay $src1" >&2; exit 1; }

size() { stat -f%z "$1" 2>/dev/null || stat -c%s "$1"; }

s0=$(size "$src0")
s1=$(size "$src1")
echo "ROM0: $src0 ($s0 bytes)"
echo "ROM1: $src1 ($s1 bytes)"

# r8.c map flash0 = 64 MB @ 0xE0000000, flash1 = 32 MB @ 0xF0000000.
# File ngan hon van chay (phan con lai = 0), chi canh bao.
if [ "$s0" -lt $((64 * 1024 * 1024)) ]; then
    echo "CANH BAO: ROM0 < 64 MB, phan thieu se doc ra 0x00" >&2
fi
if [ "$s1" -lt $((32 * 1024 * 1024)) ]; then
    echo "CANH BAO: ROM1 < 32 MB, phan thieu se doc ra 0x00" >&2
fi

cp -f "$src0" "$OUT/gang100.bin"
cp -f "$src1" "$OUT/gang200.bin"
echo "-> $OUT/gang100.bin"
echo "-> $OUT/gang200.bin"
