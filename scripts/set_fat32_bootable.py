#!/usr/bin/env python3
"""Check or set Canon Magic Lantern BOOTDISK + EOS_DEVELOP flags on a FAT32 SD card.

Canon FAT32 VBR offsets (standard across EOS / DIGIC X):
  0x47 (11 bytes): b"EOS_DEVELOP"  (replaces FAT32 volume label field in VBR)
  0x52 ( 8 bytes): b"BOOTDISK"     (replaces "FAT32   " fs-type string in VBR)
Unlike ExFAT, FAT32 has no VBR checksum sector, so only sector 0 is touched.

Usage:
  sudo python3 scripts/set_fat32_bootable.py /dev/disk4s1 --check
  sudo python3 scripts/set_fat32_bootable.py /dev/disk4s1
"""

import os
import subprocess
import sys

OFF_EOS = 0x47
OFF_BOOT = 0x52
TAG_EOS = b"EOS_DEVELOP"
TAG_BOOT = b"BOOTDISK"


def main():
    if len(sys.argv) < 2 or not sys.argv[1].startswith("/dev/"):
        print("Usage: sudo python3 scripts/set_fat32_bootable.py /dev/diskXsY [--check]")
        return 2

    dev = sys.argv[1]
    check_only = "--check" in sys.argv[2:]
    rdev = dev.replace("/dev/disk", "/dev/rdisk", 1) if dev.startswith("/dev/disk") else dev

    if os.geteuid() != 0:
        print("Error: requires sudo to access raw", rdev)
        return 1

    if not check_only:
        subprocess.run(["diskutil", "unmount", dev], check=False)

    mode = "rb" if check_only else "r+b"
    with open(rdev, mode, buffering=0) as f:
        sec = bytearray(f.read(512))
        if len(sec) != 512 or sec[510:512] != b"\x55\xaa":
            print(f"Refusing {dev}: invalid boot sector signature (not 0x55AA).")
            return 1

        # Sanity-check FAT32 BPB (bytes/sector == 512, root_entries == 0, fatsz16 == 0)
        bps = int.from_bytes(sec[11:13], "little")
        root_ent = int.from_bytes(sec[17:19], "little")
        fatsz16 = int.from_bytes(sec[22:24], "little")
        if bps != 512 or root_ent != 0 or fatsz16 != 0:
            print(f"Refusing {dev}: BPB does not look like FAT32 (bps={bps}, root={root_ent}, fatsz16={fatsz16}).")
            return 1

        cur_eos = bytes(sec[OFF_EOS:OFF_EOS + len(TAG_EOS)])
        cur_boot = bytes(sec[OFF_BOOT:OFF_BOOT + len(TAG_BOOT)])
        print(f"Device : {dev} ({rdev})")
        print(f"  @0x47: {cur_eos!r}")
        print(f"  @0x52: {cur_boot!r}")

        if cur_eos == TAG_EOS and cur_boot == TAG_BOOT:
            print("Status : ALREADY BOOTABLE (EOS_DEVELOP + BOOTDISK set).")
            return 0

        if check_only:
            print("Status : NOT bootable yet (--check mode, nothing written).")
            return 0

        sec[OFF_EOS:OFF_EOS + len(TAG_EOS)] = TAG_EOS
        sec[OFF_BOOT:OFF_BOOT + len(TAG_BOOT)] = TAG_BOOT
        f.seek(0)
        f.write(sec)
        f.flush()
        os.fsync(f.fileno())
        print("Status : WRITTEN EOS_DEVELOP (@0x47) + BOOTDISK (@0x52) cleanly.")

    subprocess.run(["diskutil", "mount", dev], check=False)
    return 0


if __name__ == "__main__":
    sys.exit(main())
