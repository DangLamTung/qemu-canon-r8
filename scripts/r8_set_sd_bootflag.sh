#!/bin/bash
# Set (or check) the Canon BOOTDISK + EOS_DEVELOP flags on an ExFAT SD card
# so an EOS R8 will chainload autoexec.bin from it.
#
# Usage:
#   ./scripts/r8_set_sd_bootflag.sh                 # auto-detect the mounted SD
#   ./scripts/r8_set_sd_bootflag.sh --check         # read-only, report only
#   ./scripts/r8_set_sd_bootflag.sh /dev/disk4s1    # explicit partition
#   ./scripts/r8_set_sd_bootflag.sh /dev/disk4s1 --check
#
# Notes:
#  - The flags live in the ExFAT VBR (Main + Backup), NOT in files, so copying
#    files to the card never sets them: re-run this after formatting/copying.
#  - Writing raw /dev/rdisk* needs sudo (the helper will tell you).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TOOL="$ROOT/scripts/set_exfat_bootable.py"

CHECK=""
TARGET=""
for a in "$@"; do
  case "$a" in
    --check) CHECK="--check" ;;
    /dev/*)  TARGET="$a" ;;
    *) echo "Unknown argument: $a" >&2; exit 2 ;;
  esac
done

if [ -z "$TARGET" ]; then
  echo "== Looking for a mounted ExFAT volume (SD card) =="
  for vol in /Volumes/*; do
    [ -d "$vol" ] || continue
    info="$(diskutil info "$vol" 2>/dev/null || true)"
    fstype="$(printf '%s\n' "$info" | awk -F: '/File System Personality|Type \(Bundle\)/{gsub(/^ +/,"",$2); print $2; exit}')"
    dev="$(printf '%s\n' "$info" | awk -F: '/Device Node/{gsub(/^ +/,"",$2); print $2; exit}')"
    case "$fstype" in
      *[Ee]xFAT*|*[Ff][Aa][Tt]32*)
        echo "  found: $vol  ($fstype)  -> $dev"
        if [ -z "$TARGET" ]; then TARGET="$dev"; fi
        ;;
    esac
  done
fi

if [ -z "$TARGET" ]; then
  echo "Error: no ExFAT SD card found. Insert the card (or pass a device, e.g. /dev/disk4s1)." >&2
  exit 1
fi

echo "== Target: $TARGET =="
echo "== Read-only check first =="
python3 "$TOOL" "$TARGET" --check || true

if [ -n "$CHECK" ]; then
  echo "== --check requested; nothing written. =="
  exit 0
fi

echo
echo "== Writing BOOTDISK + EOS_DEVELOP (needs sudo) =="
sudo python3 "$TOOL" "$TARGET"

echo
echo "== Verify =="
python3 "$TOOL" "$TARGET" --check
echo
echo "Done. Copy ML/ + autoexec.bin to the card, then EOS R8 will chainload it."
