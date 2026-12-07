#!/usr/bin/env python3
"""Produce a Canon EOS R8 (1.5.0, `gang100.bin`) ROM patch for XPan 2.71:1.

What it patches
---------------
`GetMultishotCropInfo` (0xE066CB6C) computes the photo height for each aspect
ratio id.  The `16:9` slot (ids 1 / 5 / 8) is hard-coded as:

    0xE066CC7C  mul.w   r0, r9, r5           ; r0 = active_w * disp_h
    0xE066CC80  lsls    r1, r4, #1           ; r1 = 2 * disp_w
    0xE066CC82  str.w   r9, [r8]             ; *out_w = active_w
    0xE066CC86  add.w   r0, r0, r0, lsl #3   ; r0 *= 9
    0xE066CC8A  add.w   r0, r0, r0, lsl #1   ; r0 *= 3   -> total 27
    0xE066CC8E  blx     0xE0772638           ; r0 /= r1
    0xE066CC92  lsrs    r0, r0, #4           ; r0 /= 16  -> *27/32

    720x480, active_w=720  ->  480*27/32 = 405 px  (16:9)

This tool replaces the instruction at 0xE066CC8A only (same 4-byte-aligned
page 0xE066C000, so a single 4 KiB MMU remap covers it):

    XPan  --mult 18 :  lsls r0, r0, #1 ; nop     -> *18/32 -> 270 px (2.67:1)
    stock --mult 27 :  add.w r0, r0, r0, lsl #1  -> *27/32 -> 405 px (16:9)

Usage
-----
    python3 scripts/r8_native_xpan_patch.py --check
    python3 scripts/r8_native_xpan_patch.py --out /tmp/gang100.xpan.bin
    python3 scripts/r8_native_xpan_patch.py --revert --out /tmp/gang100.stock.bin

Exit codes: 0 ok, 1 unexpected ROM bytes, 2 usage error.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile

ROM_BASE = 0xE0000000
PATCH_ADDR = 0xE066CC8A

STOCK = bytes.fromhex("00eb4000")      # add.w r0, r0, r0, lsl #1   (*3, total 27)
XPAN = bytes.fromhex("400000bf")       # lsls  r0, r0, #1 ; nop      (*2, total 18)

MULT_TO_BYTES = {27: STOCK, 18: XPAN}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()


def disasm(blob, addr):
    """Disassemble 4 bytes at `addr` with the ARM 13.3 objdump if available."""
    cands = [
        "arm-none-eabi-objdump",
        "/Users/tungdl/Documents/MagicLatern/toolchain/"
        "arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin/arm-none-eabi-objdump",
    ]
    for exe in cands:
        if os.path.sep in exe and not os.path.exists(exe):
            continue
        with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as tf:
            tf.write(blob)
            tmp = tf.name
        try:
            out = subprocess.run(
                [exe, "-D", "-b", "binary", "-m", "arm", "-M", "force-thumb",
                 f"--adjust-vma=0x{addr:X}", tmp],
                capture_output=True, text=True).stdout
            lines = [l.strip() for l in out.splitlines() if l.strip().startswith(f"{addr:08x}:".replace("0x", ""))]
            os.unlink(tmp)
            return lines[0] if lines else out.splitlines()[-1].strip()
        except FileNotFoundError:
            os.unlink(tmp)
            continue
        except Exception:
            try:
                os.unlink(tmp)
            except OSError:
                pass
            continue
    return "(objdump not found)"


def main(argv=None):
    ap = argparse.ArgumentParser(description="R8 1.5.0 XPan 2.71:1 ROM patch")
    ap.add_argument("--rom", default="qemu_model/flash/gang100.bin")
    ap.add_argument("--out", help="write the patched ROM here")
    ap.add_argument("--mult", type=int, choices=(18, 27), default=18,
                    help="18 = XPan 2.71:1 (default), 27 = stock 16:9")
    ap.add_argument("--revert", action="store_true", help="same as --mult 27")
    ap.add_argument("--check", action="store_true", help="only verify, write nothing")
    args = ap.parse_args(argv)

    if not os.path.isfile(args.rom):
        print(f"error: ROM not found: {args.rom}", file=sys.stderr)
        return 2

    want_mult = 27 if args.revert else args.mult
    want = MULT_TO_BYTES[want_mult]

    with open(args.rom, "rb") as f:
        rom = bytearray(f.read())

    off = PATCH_ADDR - ROM_BASE
    if off < 0 or off + 4 > len(rom):
        print(f"error: patch address outside ROM (size={len(rom)})", file=sys.stderr)
        return 2

    cur = bytes(rom[off:off + 4])
    print(f"ROM            : {args.rom}  ({len(rom)} bytes, sha256 {sha256(args.rom)[:16]}...)")
    print(f"patch address  : 0x{PATCH_ADDR:08X}  (page 0x{PATCH_ADDR & ~0xFFF:08X})")
    print(f"current bytes  : {cur.hex()}   {disasm(cur, PATCH_ADDR)}")

    known = {v: k for k, v in MULT_TO_BYTES.items()}
    if cur not in known:
        print("error: ROM bytes are neither stock nor XPan — refusing to patch.",
              file=sys.stderr)
        return 1
    print(f"current mult   : *{known[cur]}/32  "
          f"({'stock 16:9' if known[cur] == 27 else 'XPan 2.71:1'})")

    if cur == want:
        print(f"already *{want_mult}/32 — nothing to do")
        return 0

    print(f"new bytes      : {want.hex()}   {disasm(want, PATCH_ADDR)}")
    h = 480 * want_mult // 32
    print(f"expected height: 480*{want_mult}/32 = {h} px  "
          f"(720/{h} = {720 / h:.3f}:1)   [on the 720x480 LV buffer]")

    if args.check:
        print("--check: no file written")
        return 0
    if not args.out:
        print("error: --out is required to write a patched ROM", file=sys.stderr)
        return 2

    rom[off:off + 4] = want
    with open(args.out, "wb") as f:
        f.write(rom)
    with open(args.out, "rb") as f:
        f.seek(off)
        back = f.read(4)
    assert back == want, "post-write verification failed"
    print(f"wrote          : {args.out}  ({len(rom)} bytes, sha256 {sha256(args.out)[:16]}...)")
    print("verified       : re-read bytes match")
    return 0


if __name__ == "__main__":
    sys.exit(main())
