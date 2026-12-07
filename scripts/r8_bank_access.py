#!/usr/bin/env python3
"""Show how Canon R8 1.5.0 code reaches and uses a ROM address.

Given a ROM address (a table base, a string, a descriptor), print every
`ldr rX, [pc, #N]` whose literal pool entry equals that address, together with
the few instructions that follow. That is enough to tell a signed table lookup
(`ldrsh`) from an unsigned one (`ldrh`), a byte table (`ldrb`), a pointer table
(`ldr`), or a string passed to the assert/log helper.

This is the tool that would have prevented two wrong conclusions: matching only
the exact base address, and mistaking a decoder table (`ldrsh` + chained
lookups) for a mode map.

Usage:
    python3 scripts/r8_bank_access.py 0xE1F48360
    python3 scripts/r8_bank_access.py 0xE0F3AA58 --context 8
"""
import argparse
import re
import struct
import subprocess

ROM = "qemu_model/flash/gang100.bin"
BASE = 0xE0000000


def load(path=ROM, base=BASE):
    rom = open(path, "rb").read()
    return rom, base, base + len(rom)


def find_pool_entries(rom, base, target, window=0):
    """ROM words equal to `target` (window=0), or within +/-`window` of it.

    A table is frequently loaded as `base + k*2`, so the literal may point a
    little past the base. Searching only the exact address silently reports
    "no references" for tables that are in fact referenced - that mistake was
    made once already, hence the window.
    """
    pools = []
    for off in range(0, len(rom) - 4, 4):
        v = struct.unpack_from("<I", rom, off)[0]
        if window == 0:
            if v == target:
                pools.append((base + off, v))
        elif target - window <= v <= target + window and v >= base:
            pools.append((base + off, v))
    return pools


def dis(rom, base, lo, hi):
    open("/tmp/_r8bank.bin", "wb").write(rom[lo - base:hi - base])
    out = subprocess.run(
        ["arm-none-eabi-objdump", "-D", "-b", "binary", "-m", "arm",
         "-M", "force-thumb", f"--adjust-vma=0x{lo:X}", "/tmp/_r8bank.bin"],
        capture_output=True, text=True).stdout
    return [l for l in out.splitlines() if re.match(r"^[0-9a-f]+:", l)]


def users_of_pool(rom, base, end, pool, knib):
    """Instructions in the same function that load a literal from `pool`."""
    lo = max(base, pool - 0x400)
    hi = min(end, pool + 4)
    lines = dis(rom, base, lo, hi)
    hits = []
    for idx, line in enumerate(lines):
        m = re.search(rf"@\s*\(0x{pool:08x}\)", line)
        if not m:
            continue
        hits.append((line.strip(), lines[idx + 1:idx + 1 + knib]))
    return hits


def describe(follow):
    kinds = []
    for l in follow:
        for pat, name in ((r"\bldrsh", "signed u16 lookup"),
                          (r"\bldrh", "unsigned u16 lookup"),
                          (r"\bldrb", "byte lookup"),
                          (r"\bldrd", "64-bit pair"),
                          (r"\bldr\b", "word/pointer load"),
                          (r"\bbl\s+0xe086c5fc", "assert(file,0,line)"),
                          (r"\bbl\s+0xe086a8d8", "debug log")):
            if re.search(pat, l):
                kinds.append(name)
                break
    return sorted(set(kinds))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("target", help="ROM address, e.g. 0xE1F48360")
    ap.add_argument("--context", type=int, default=6,
                    help="instructions to show after each load (default 6)")
    ap.add_argument("--window", type=lambda s: int(s, 0), default=0,
                    help="also accept literals within +/-N of the target "
                         "(e.g. --window 0x400); default: exact only")
    args = ap.parse_args()

    rom, base, end = load()
    target = int(args.target, 16)
    if not (base <= target < end):
        print(f"0x{target:08X} is outside the ROM image")
        return 2

    pools = find_pool_entries(rom, base, target, args.window)
    print(f"target 0x{target:08X}: {len(pools)} literal-pool entr"
          f"{'y' if len(pools) == 1 else 'ies'}"
          + (f" (window +/-0x{args.window:X})" if args.window else ""))
    if not pools:
        print("  no literal points here - it is reached by base+index at run time")
        return 0

    for pool, value in pools:
        hits = users_of_pool(rom, base, end, pool, args.context)
        delta = value - target
        tag = f" (base{delta:+#x})" if delta else ""
        print(f"\npool 0x{pool:08X} -> 0x{value:08X}{tag}: {len(hits)} load site(s)")
        for insn, follow in hits:
            kinds = describe(follow)
            print(f"  {insn}")
            for l in follow:
                print(f"      {l.strip()}")
            if kinds:
                print(f"      => {', '.join(kinds)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
