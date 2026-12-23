#!/usr/bin/env python3
"""Run Canon's EDW Bayer pool code (R8 1.5.0 ROM) in Unicorn, stock vs 12-slot patch.
Covers: allocation E05B0806, acquire E05AFC56, submit E05B016A, release E05AEEFA.
Stubbed: log, malloc, pool allocator, semaphores, assert. No DMA, no encoder.
Usage: emulate_edw_slots.py gang100.bin
"""
import struct, sys
from unicorn import *
from unicorn.arm_const import *
BASE = 0xE0000000
EDW, WORK, SP, HEAP, RET = 0x100000, 0x200000, 0x3F0000, 0x300000, 0x500000
FRAME = 5640 * 2116

def run(patched):
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    rom = open(sys.argv[1], "rb").read()
    uc.mem_map(BASE, (len(rom) + 0xFFF) & ~0xFFF); uc.mem_write(BASE, rom)
    uc.mem_map(0, 0x600000)
    w = lambda a, v: uc.mem_write(a, struct.pack("<I", v))
    r = lambda a: struct.unpack("<I", uc.mem_read(a, 4))[0]
    if patched:
        assert uc.mem_read(0xE05B081C, 2) == b"\x06\x20" and r(0xE05B0C38) == 0x016D4DE0
        uc.mem_write(0xE05B081C, b"\x0c\x20"); w(0xE05B0C38, 0x00B6A6F0)
    st = dict(heap=HEAP, pool=0x13900000, allocs=[], heapsz=[], asserts=0)
    def stub(uc, a, size, _):
        reg = lambda i: uc.reg_read(UC_ARM_REG_R0 + i)
        ret = 0
        if a == 0xE086A0A0:
            st["heapsz"].append(reg(0)); ret = st["heap"]; st["heap"] += (reg(0) + 15) & ~15
        elif a == 0xE0771168:
            n = (reg(1) + 255) & ~255; ret = st["pool"]; st["pool"] += n
            st["allocs"].append((reg(0), ret, reg(1))); uc.reg_write(UC_ARM_REG_R1, 0)
        elif a == 0xE086C5FC: st["asserts"] += 1
        elif a not in (0xE086A8D8, 0xE086C6BC, 0xE086C40C, 0xE086C496): return
        uc.reg_write(UC_ARM_REG_R0, ret)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    uc.hook_add(UC_HOOK_CODE, stub, begin=0xE0770000, end=0xE0772000)
    uc.hook_add(UC_HOOK_CODE, stub, begin=0xE086A000, end=0xE086D000)
    def call(fn, *regs, stack=()):
        for i, v in enumerate(regs): uc.reg_write(UC_ARM_REG_R0 + i, v)
        for i, v in enumerate(stack): w(SP + 4 * i, v)
        uc.reg_write(UC_ARM_REG_SP, SP); uc.reg_write(UC_ARM_REG_LR, RET | 1)
        uc.emu_start(fn | 1, RET, count=200000)
        assert uc.reg_read(UC_ARM_REG_PC) == RET, hex(uc.reg_read(UC_ARM_REG_PC))
        return uc.reg_read(UC_ARM_REG_R0)
    w(EDW + 4, 3); w(EDW + 0x2FF3C, WORK)
    call(0xE05B0806, EDW)
    n, sz, arr = r(WORK + 0x2C), r(WORK + 0x30), r(WORK + 0x48)
    states = lambda: "".join(str(r(arr + 56 * i)) for i in range(n))
    print(f"\n{'12-slot patch' if patched else 'stock'}: count={n} size={sz:#x} array={st['heapsz']} bytes")
    a = st["allocs"]
    print(f"  pool allocations={len(a)} total={st['pool']-0x13900000} frame fits={sz >= FRAME} spare={sz-FRAME}")
    assert len({x[1] for x in a}) == n and st["heapsz"][0] == 56 * n
    print("  after alloc", states())
    REQ, OUT, OSZ, got = 0x400000, 0x401000, 0x401010, []
    for _ in range(n + 1):
        uc.mem_write(REQ, bytes(64)); w(REQ + 0x28, OUT); w(REQ + 0x2C, OSZ)
        rc = call(0xE05AFC56, EDW, REQ); got.append((rc, r(OUT), r(OSZ)))
    ok = sum(1 for g in got if g[0] == 0 and g[1])
    print(f"  acquire: {ok} succeed, call {n+1} returns rc={got[n][0]} addr={got[n][1]:#x}; states {states()}")
    assert ok == n and [g[1] for g in got[:n]] == [x[1] for x in a]
    F = 0x402000
    for i in range(n):  # submit frame i, as mvrCreateCvram does (via E05B0950)
        uc.mem_write(F, bytes(0x700)); w(F + 0x28, got[i][1]); w(F + 0x60, 493 + i)
        call(0xE05B016A, EDW, F, 0, 0)
    print("  submit all:", states())
    for i in range(n):  # encode complete, flag 3
        call(0xE05AEEFA, EDW, 0, 0, 0, stack=(got[i][1], 0, 3))
    print("  encode-complete all:", states(), "(last frame stays held until the next one)")
    assert states() == "1" * (n - 1) + "4" and st["asserts"] == 0
    print("  asserts:", st["asserts"])

run(False); run(True)
