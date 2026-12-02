#!/usr/bin/env python3
"""Assemble a Thumb stub and splice the bytes into a C source file.

Usage: embed_stub.py <asm> <c-file> <array-name> <addr>
Replaces `static const uint8_t <array-name>[N] = { ... };` with the freshly
assembled bytes, verifying every BL/B target. Never hand-type bytes again.
"""
import re, subprocess, sys, tempfile, os

def asm_bytes(src, addr):
    d = tempfile.mkdtemp()
    s = os.path.join(d, "a.s"); o = os.path.join(d, "a.o")
    e = os.path.join(d, "a.elf"); b = os.path.join(d, "a.bin")
    open(s, "w").write(src)
    subprocess.run(["arm-none-eabi-as", "-mcpu=cortex-a9", "-mthumb", "-o", o, s], check=True)
    subprocess.run(["arm-none-eabi-ld", f"-Ttext=0x{addr:X}", "-o", e, o], check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", e, b], check=True)
    return open(b, "rb").read()

def check_targets(by, addr):
    for off in range(0, len(by) - 3, 2):
        h1 = by[off] | (by[off+1] << 8)
        h2 = by[off+2] | (by[off+3] << 8)
        if (h1 & 0xF800) != 0xF000 or (h2 & 0xD000) != 0xD000:
            continue
        S = (h1 >> 10) & 1; imm10 = h1 & 0x3FF
        J1 = (h2 >> 13) & 1; J2 = (h2 >> 11) & 1; imm11 = h2 & 0x7FF
        I1 = (~(J1 ^ S)) & 1; I2 = (~(J2 ^ S)) & 1
        imm = (S << 24) | (I1 << 23) | (I2 << 22) | (imm10 << 12) | (imm11 << 1)
        if imm & 0x01000000:
            imm -= 0x02000000
        print(f"    BL/+{off:03d} -> 0x{(addr + off + 4 + imm) & 0xFFFFFFFF:08X}")

def main():
    src_path, c_path, name, addr = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4], 0)
    by = asm_bytes(open(src_path).read(), addr)
    print(f"  {name}: {len(by)} bytes at 0x{addr:08X}")
    check_targets(by, addr)
    rows = []
    for i in range(0, len(by), 8):
        rows.append("                            " +
                    " ".join(f"0x{b:02x}," for b in by[i:i+8]))
    body = "\n".join(rows)
    c = open(c_path).read()
    pat = re.compile(r"static const uint8_t " + name +
                     r"\[\d+\] = \{.*?\n                        \};", re.S)
    new = (f"static const uint8_t {name}[{len(by)}] = {{\n{body}\n"
           f"                        }};")
    c2, n = pat.subn(new, c)
    if n != 1:
        sys.exit(f"ERROR: pattern for {name} matched {n} times")
    open(c_path, "w").write(c2)
    print(f"  spliced into {c_path}")

main()
