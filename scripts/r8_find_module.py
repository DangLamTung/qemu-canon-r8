#!/usr/bin/env python3
"""Locate a Canon R8 1.5.0 module's functions in gang100.bin.

Every Canon source file has an assert string `"<Module>::<file>.c"` (or similar)
in the ROM.  The code that asserts with it loads the string with a Thumb `ADR`,
i.e. `add rX, pc, #imm8*4`, whose reach is +/-4 KB.  So the module's functions
are necessarily within 4 KB of its string.  This script finds those ADR sites
and, for a range around them, lists the literal-pool values so RAM globals and
ROM tables of the module become visible.

Usage:
    python3 scripts/r8_find_module.py "Prima::MemoryNavigatorShoot.c"
    python3 scripts/r8_find_module.py 0xE0B749A0
    python3 scripts/r8_find_module.py --list          # all module strings
"""
import re
import struct
import sys

ROM = "qemu_model/flash/gang100.bin"
BASE = 0xE0000000


def load(path=ROM):
    data = open(path, "rb").read()
    return data, BASE, BASE + len(data)


def module_strings(rom, base):
    """Every readable '<...>.c' assert string with its address."""
    out = []
    for m in re.finditer(rb"[ -~]{6,80}\.c\x00", rom):
        s = m.group()[:-1].decode("latin1")
        out.append((base + m.start(), s))
    return out


def find_string(rom, base, needle):
    hits = []
    pat = needle.encode()
    pos = 0
    while True:
        i = rom.find(pat, pos)
        if i < 0:
            break
        hits.append(base + i)
        pos = i + 1
    return hits


def adr_refs(rom, base, end, target, span=0x1000):
    """Thumb ADR sites whose computed target is `target`."""
    out = []
    lo = max(base, target - span - 8)
    hi = min(end, target + 8)
    for off in range(lo - base, hi - base, 2):
        hw = struct.unpack_from("<H", rom, off)[0]
        if (hw & 0xF800) != 0xA000:      # 10100 Rd imm8 = ADR
            continue
        imm = (hw & 0xFF) * 4
        rd = (hw >> 8) & 7
        pc = (base + off + 4) & ~3
        if pc + imm == target:
            out.append((base + off, rd))
    return out


def literals_around(rom, base, addr, before=0x60, after=0x200):
    """Literal-pool words referenced by `ldr rX,[pc,#N]` near `addr`."""
    import subprocess
    lo = max(base, addr - before)
    hi = min(base + len(rom), addr + after)
    open("/tmp/_r8mod.bin", "wb").write(rom[lo - base:hi - base])
    o = subprocess.run(
        ["arm-none-eabi-objdump", "-D", "-b", "binary", "-m", "arm",
         "-M", "force-thumb", f"--adjust-vma=0x{lo:X}", "/tmp/_r8mod.bin"],
        capture_output=True, text=True).stdout
    out = {}
    for line in o.splitlines():
        m = re.search(r"@\s*\(0x([0-9a-f]+)\)", line)
        if not m:
            continue
        pool = int(m.group(1), 16)
        if not (base <= pool < base + len(rom)):
            continue
        v = struct.unpack_from("<I", rom, pool - base)[0]
        out.setdefault(v, pool)
    return out


def main():
    rom, base, end = load()
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    arg = sys.argv[1]
    if arg == "--list":
        for a, s in module_strings(rom, base):
            if any(k in s for k in ("Prima", "Engine", "MovieDS", "Imager", "ImgSche")):
                print(f"0x{a:08X}  {s}")
        return 0
    if arg.startswith("0x"):
        addr = int(arg, 16)
        name = "?"
    else:
        name = arg
        hits = find_string(rom, base, name)
        if not hits:
            print(f"string not found: {name}")
            return 2
        addr = hits[0]
        print(f"{name} @ 0x{addr:08X} ({len(hits)} occurrence(s))")
    sites = adr_refs(rom, base, end, addr)
    print(f"ADR sites ({len(sites)}):")
    for a, rd in sites:
        print(f"  0x{a:08X}  (adr r{rd})")
    for a, _ in sites[:4]:
        lits = literals_around(rom, base, a)
        if not lits:
            continue
        print(f"\nliterals near 0x{a:08X}:")
        for v, pool in sorted(lits.items()):
            if 0x1000 <= v < 0x20000000:
                tag = "RAM"
            elif 0xE0000000 <= v < 0xE4000000:
                tag = "ROM"
            else:
                tag = "imm"
            extra = ""
            if tag == "ROM":
                t = rom[v - base:v - base + 48].split(b"\x00")[0]
                if len(t) >= 4 and all(32 <= c < 127 for c in t):
                    extra = " " + repr(t.decode("latin1"))
            print(f"   @0x{pool:08X} -> 0x{v:08X} [{tag}]{extra}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
