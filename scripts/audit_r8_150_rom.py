#!/usr/bin/env python3
"""
Read-only audit of Canon EOS R8 1.5.0 ROM (gang100.bin) vs Magic Lantern
platform/R8.150 (consts.h, Makefile, stubs.S, state-object.h).
Verifies boot hooks, MMU copy table, RESTARTSTART, verified 1.5.0 constants,
and function stub sanity so QEMU results transfer safely toward real hardware.
"""
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM_PATH = os.path.join(HERE, "qemu_model", "flash", "gang100.bin")
PLAT_DIR = os.path.join(HERE, "ml_build_r8_150", "platform", "R8.150")
CONSTS_PATH = os.path.join(PLAT_DIR, "consts.h")
MAKEFILE_PATH = os.path.join(PLAT_DIR, "Makefile")
STUBS_PATH = os.path.join(PLAT_DIR, "stubs.S")
SOBJ_PATH = os.path.join(PLAT_DIR, "include", "platform", "state-object.h")

ROM_BASE = 0xE0000000


def read_u32(rom: bytes, addr: int) -> int:
    off = addr - ROM_BASE
    assert 0 <= off <= len(rom) - 4, f"Address out of ROM bounds: {hex(addr)}"
    return struct.unpack_from("<I", rom, off)[0]


def read_u16(rom: bytes, addr: int) -> int:
    off = addr - ROM_BASE
    assert 0 <= off <= len(rom) - 2, f"Address out of ROM bounds: {hex(addr)}"
    return struct.unpack_from("<H", rom, off)[0]


def decode_thumb2_bl(rom: bytes, addr: int) -> int:
    hw1 = read_u16(rom, addr)
    hw2 = read_u16(rom, addr + 2)
    assert (hw1 & 0xF800) == 0xF000 and (hw2 & 0xD000) == 0xD000, (
        f"Not a Thumb-2 BL at {hex(addr)}: {hw1:04x} {hw2:04x}"
    )
    S = (hw1 >> 10) & 1
    imm10 = hw1 & 0x3FF
    J1 = (hw2 >> 13) & 1
    J2 = (hw2 >> 11) & 1
    imm11 = hw2 & 0x7FF
    I1 = (~(J1 ^ S)) & 1
    I2 = (~(J2 ^ S)) & 1
    disp = (S << 24) | (I1 << 23) | (I2 << 22) | (imm10 << 12) | (imm11 << 1)
    if S:
        disp -= 1 << 25
    return addr + 4 + disp


def parse_defines(text: str) -> dict[str, int]:
    defs: dict[str, int] = {}
    for m in re.finditer(r"^\s*#define\s+([A-Z0-9_]+)\s+(0x[0-9a-fA-F]+|\d+)\b", text, re.M):
        defs[m.group(1)] = int(m.group(2), 0)
    return defs


def main() -> int:
    for p in (ROM_PATH, CONSTS_PATH, MAKEFILE_PATH, STUBS_PATH, SOBJ_PATH):
        if not os.path.isfile(p):
            print(f"[FAIL] Missing required file: {p}")
            return 1

    rom = open(ROM_PATH, "rb").read()
    consts_txt = open(CONSTS_PATH, "r").read()
    makefile_txt = open(MAKEFILE_PATH, "r").read()
    stubs_txt = open(STUBS_PATH, "r").read()
    sobj_txt = open(SOBJ_PATH, "r").read()

    defs = parse_defines(consts_txt)
    errors: list[str] = []

    def check(cond: bool, msg: str):
        if not cond:
            errors.append(msg)
        else:
            print(f"[OK] {msg}")

    # 1. Verify all 7 BR_* boot hooks
    dcache1 = decode_thumb2_bl(rom, defs["BR_DCACHE_CLN_1"])
    icache1 = decode_thumb2_bl(rom, defs["BR_ICACHE_INV_1"])
    dcache2 = decode_thumb2_bl(rom, defs["BR_DCACHE_CLN_2"])
    icache2 = decode_thumb2_bl(rom, defs["BR_ICACHE_INV_2"])
    bzero32 = decode_thumb2_bl(rom, defs["BR_BZERO32"])
    create_itask = decode_thumb2_bl(rom, defs["BR_CREATE_ITASK"])

    check(dcache1 == dcache2 == 0xE08693C8,
          f"BR_DCACHE_CLN_1/2 ({hex(defs['BR_DCACHE_CLN_1'])}, {hex(defs['BR_DCACHE_CLN_2'])}) -> bl {hex(dcache1)}")
    check(icache1 == icache2 == 0xE086949C,
          f"BR_ICACHE_INV_1/2 ({hex(defs['BR_ICACHE_INV_1'])}, {hex(defs['BR_ICACHE_INV_2'])}) -> bl {hex(icache1)}")
    check(bzero32 == 0xE086C6C0 and read_u16(rom, defs["BR_BZERO32"] - 4) == 0x2178,
          f"BR_BZERO32 ({hex(defs['BR_BZERO32'])}) -> bl {hex(bzero32)} (init_task struct size 0x78)")
    check(create_itask == 0xE02B7864 and read_u16(rom, defs["BR_CREATE_ITASK"] - 4) == 0x490D,
          f"BR_CREATE_ITASK ({hex(defs['BR_CREATE_ITASK'])}) -> bl {hex(create_itask)}")

    br_cstart = defs["BR_BR_CSTART"]
    ldr_hw = read_u16(rom, br_cstart)
    orr_hw1 = read_u16(rom, br_cstart + 2)
    orr_hw2 = read_u16(rom, br_cstart + 4)
    bx_hw = read_u16(rom, br_cstart + 6)
    lit_addr = ((br_cstart + 4) & ~3) + (ldr_hw & 0xFF) * 4
    cstart_lit = read_u32(rom, lit_addr)
    check((ldr_hw & 0xFF00) == 0x4800 and orr_hw1 == 0xF040 and orr_hw2 == 0x0001 and bx_hw == 0x4700 and cstart_lit == 0xE0100023,
          f"BR_BR_CSTART ({hex(br_cstart)}) -> ldr r0,[{hex(lit_addr)}]={hex(cstart_lit)}; orr r0,#1; bx r0")

    # 2. Verify RESTARTSTART in Makefile vs cstart user_mem_start literal
    m_rs = re.search(r"^\s*RESTARTSTART\s*=\s*(0x[0-9a-fA-F]+)", makefile_txt, re.M)
    assert m_rs, "RESTARTSTART missing in Makefile"
    restartstart = int(m_rs.group(1), 16)
    user_mem_raw = read_u32(rom, 0xE01001A4)
    expected_rs = (user_mem_raw & ~7) + 0x800
    check(restartstart == expected_rs,
          f"RESTARTSTART ({hex(restartstart)}) == ({hex(user_mem_raw)} & ~7) + 0x800 ({hex(expected_rs)})")

    # 3. Verify CANON_ORIG_MMU_TABLE_ADDR vs copy_mmu_tables (0xe000c8e8)
    orig_mmu = defs["CANON_ORIG_MMU_TABLE_ADDR"]
    # 0xe000c8f6: f44f 4592 (mov.w r5, #0x4900), 0xe000c8fa: f04f 4160 (mov.w r1, #0xe0000000)
    check(
        orig_mmu == 0xE0000000
        and read_u16(rom, 0xE000C8F6) == 0xF44F and read_u16(rom, 0xE000C8F8) == 0x4592
        and read_u16(rom, 0xE000C8FA) == 0xF04F and read_u16(rom, 0xE000C8FC) == 0x4160,
        f"CANON_ORIG_MMU_TABLE_ADDR ({hex(orig_mmu)}) matches copy_mmu_tables @ 0xe000c8e8 (size 0x4900)"
    )

    # 4. Verify 1.5.0 RAM/MMIO literals & EDMAC/StateObject tables in ROM
    literal_checks = [
        ("MALLOC_STRUCT_ADDR", defs["MALLOC_STRUCT_ADDR"], 1),
        ("DRYOS_ASSERT_HANDLER", defs["DRYOS_ASSERT_HANDLER"], 1),
        ("DRYOS_SGI_HANDLERS_PTR", defs["DRYOS_SGI_HANDLERS_PTR"], 1),
        ("CURRENT_GUI_MODE", 0x7930, 1),
        ("DISPLAY_IS_ON", 0x10340, 1),
        ("LV_OVERLAYS_MODE", 0x1EAA0, 1),
        ("GMT_FUNCTABLE", defs["GMT_FUNCTABLE"], 1),
        ("XCM_PTR", 0x145950, 1),
        ("LVAE_STRUCT", defs["LVAE_STRUCT"], 1),
        ("MEMIARB_PID_TABLE", defs["MEMIARB_PID_TABLE"], 1),
        ("MEMIARB_ENABLED", defs["MEMIARB_ENABLED"], 1),
        ("RAW_LV_IMGC_STATE", defs["RAW_LV_IMGC_STATE"], 1),
        ("EDMAC_DX_CHANNEL_TABLE", defs["EDMAC_DX_CHANNEL_TABLE"], 1),
    ]
    for name, val, min_hits in literal_checks:
        pat = struct.pack("<I", val)
        cnt = rom.count(pat)
        check(cnt >= min_hits, f"{name} ({hex(val)}) found {cnt} literal ref(s) in ROM")

    # Verify EDMAC_DX_CHANNEL_TABLE[8].base == RAW_LV_EDMAC_CHANNEL_ADDR
    edmac_tbl = defs["EDMAC_DX_CHANNEL_TABLE"]
    raw_ch = defs["RAW_LV_EDMAC_CHANNEL_NUM"]
    raw_base = defs["RAW_LV_EDMAC_CHANNEL_ADDR"]
    ch8_base = read_u32(rom, edmac_tbl + raw_ch * 0x14)
    check(ch8_base == raw_base,
          f"EDMAC_DX_CHANNEL_TABLE[{raw_ch}].base ({hex(ch8_base)}) == RAW_LV_EDMAC_CHANNEL_ADDR ({hex(raw_base)})")

    # Verify SENSOR_DRIVER_STATE in state-object.h has a ROM literal ref
    m_sds = re.search(r"#define\s+SENSOR_DRIVER_STATE\s+\(\*\(struct\s+state_object\s+\*\*\)(0x[0-9a-fA-F]+)\)", sobj_txt)
    assert m_sds, "SENSOR_DRIVER_STATE macro missing in state-object.h"
    sds_addr = int(m_sds.group(1), 16)
    sds_cnt = rom.count(struct.pack("<I", sds_addr))
    check(sds_cnt >= 1, f"SENSOR_DRIVER_STATE ({hex(sds_addr)}) found {sds_cnt} literal ref(s) in ROM")

    # 5. Verify all FN stubs in stubs.S (including SRAM0 code copied from 0xe23a208c -> 0xdffc7000..0xdffc7f38)
    sram0_src = read_u32(rom, 0xE01000D8)
    sram0_dst = read_u32(rom, 0xE01000DC)
    sram0_end = read_u32(rom, 0xE01000E0)
    check(sram0_dst < sram0_end and sram0_src >= ROM_BASE,
          f"Boot SRAM0 copy: {hex(sram0_src)} -> {hex(sram0_dst)}..{hex(sram0_end)}")

    fn_cnt = 0
    bad_fns: list[str] = []
    for m in re.finditer(r"^\s*(THUMB_FN|ARM32_FN)\s*\(\s*(0x[0-9a-fA-F]+)\s*,\s*([^,\)\s]+)", stubs_txt, re.M):
        kind, addr_s, sym = m.group(1), m.group(2), m.group(3)
        addr = int(addr_s, 16)
        fn_cnt += 1
        if addr == 0xE9999999 and sym == "PlayMovieGuideApp_handler":
            # Intentional sentinel used only for dialog pointer comparison (never branched to)
            continue
        if sram0_dst <= addr < sram0_end:
            off = (sram0_src + (addr - sram0_dst)) - ROM_BASE
        else:
            off = addr - ROM_BASE
        if addr == 0 or off < 0 or off > len(rom) - 4:
            bad_fns.append(f"{sym}={addr_s} out of ROM")
            continue
        if kind == "THUMB_FN" and (addr & 1):
            bad_fns.append(f"{sym}={addr_s} odd THUMB_FN")
            continue
        raw4 = rom[off:off + 4]
        if raw4 in (b"\x00\x00\x00\x00", b"\xff\xff\xff\xff") or all(0x20 <= b < 0x7F for b in raw4):
            bad_fns.append(f"{sym}={addr_s} invalid bytes {raw4.hex()}")
    check(len(bad_fns) == 0 and fn_cnt > 100, f"stubs.S verified {fn_cnt} FN entries (bad={len(bad_fns)})")
    for b in bad_fns:
        print("  [BAD STUB]", b)

    print(f"=== R8 1.5.0 ROM AUDIT: errors={len(errors)} ===")
    for e in errors:
        print("  [ERROR]", e)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
