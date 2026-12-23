#!/usr/bin/env python3
"""Run the R8 1.5.0 ROM code that asks for work memory 97 (CRM encoder output buffers).

Usage: emulate_res97.py gang100.bin
Executes E05E2B06..E05E2BB2 (inside "StartQEncode", E05E2A46) and the real allocator E0122CEC.
Stubbed: log, assert (stops the run), malloc/free, semaphore take/give, channel counters
(E012621A), and algsmgrAddEncBuffer E05E142C (arguments are printed). The RscMgr message queue is
replaced by a direct call, so scheduling and memory already held by other users are NOT modelled.
"""
import sys
from unicorn import *
from unicorn.arm_const import *
ROM = open(sys.argv[1], 'rb').read()
BASE, ALGS, JOB, HEAP = 0xE0000000, 0x220000, 0x230000, 0x240000

def run(rid, memmap=0):
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    u.mem_map(BASE, (len(ROM) + 0xFFFFF) & ~0xFFFFF); u.mem_write(BASE, ROM)
    u.mem_map(0, 0x400000)
    W = lambda a, v: u.mem_write(a, (v & 0xFFFFFFFF).to_bytes(4, 'little'))
    rd = lambda a: int.from_bytes(u.mem_read(a, 4), 'little')
    R = u.reg_read
    for i, a in enumerate((0x200000, 0x201000, 0x202000, 0x204000)): W(0x6E74 + 4 * i, a)
    W(0x200000, memmap)
    for i in range(400): W(0x6E84 + 4 * i, 1)          # conflict list: none
    W(JOB + 8, 0x231000); W(0x231000, 18)              # codec 18 = CRM
    u.mem_write(0xE05E2B08, bytes([rid, 0x20]))        # movs r0, #rid (stock 97)
    out, heap = [], [HEAP]
    def text(p):
        b = b''
        while u.mem_read(p, 1) != b'\0': b += u.mem_read(p, 1); p += 1
        return b.decode('latin1')
    def ret(v=None):
        if v is not None: u.reg_write(UC_ARM_REG_R0, v)
        u.reg_write(UC_ARM_REG_PC, R(UC_ARM_REG_LR) | 1)
    def hook(u, a, size, _):
        if a == 0xE086A8D8:
            sp = R(UC_ARM_REG_SP)
            out.append(f'log class {R(UC_ARM_REG_R0)} level {R(UC_ARM_REG_R1)}: {text(R(UC_ARM_REG_R2))!r} '
                       f'{R(UC_ARM_REG_R3):#x} {rd(sp):#x}'); ret()
        elif a == 0xE086C5FC:
            out.append(f'ASSERT {text(R(UC_ARM_REG_R2))}:{R(UC_ARM_REG_R3)}'); u.emu_stop()
        elif a == 0xE084C6FE:                          # request(id, cb, arg) -> allocator
            q = 0x210000
            for i, v in enumerate((R(UC_ARM_REG_R0), R(UC_ARM_REG_R1), R(UC_ARM_REG_R2), 0, 0, 0, 0, 0)): W(q + 4 * i, v)
            u.reg_write(UC_ARM_REG_R0, q); u.reg_write(UC_ARM_REG_PC, 0xE0122CEC | 1)
        elif a == 0xE086A0A0: p = heap[0]; heap[0] += 0x200; ret(p)
        elif a in (0xE0869B9A, 0xE086C6BC, 0xE012621A, 0xE086C496): ret(0)
        elif a == 0xE086C40C:
            out.append(f'semaphore wait, handle [algs+0x2A4] = {rd(ALGS + 0x2A4):#x}'); ret(0)
        elif a == 0xE05E142C:
            sp = R(UC_ARM_REG_SP)
            out.append(f'AddEncBuffer addr {R(UC_ARM_REG_R3):#x}_{R(UC_ARM_REG_R2):08x} size {rd(sp):#x}'); ret(0)
    u.hook_add(UC_HOOK_CODE, hook)
    for r, v in ((UC_ARM_REG_SP, 0x380000), (UC_ARM_REG_R4, JOB), (UC_ARM_REG_R5, ALGS),
                 (UC_ARM_REG_R8, 0), (UC_ARM_REG_R10, 0)): u.reg_write(r, v)
    try: u.emu_start(0xE05E2B06 | 1, 0xE05E2BB2, count=500000)
    except UcError as e: out.append(f'emulator error {e} pc={R(UC_ARM_REG_PC):#x}')
    if R(UC_ARM_REG_PC) & ~1 == 0xE05E2BB2: out.append('reached E05E2BB2 (goes on to the encoder start)')
    return out

for rid, m in ((97, 0), (97, 1), (97, 2), (227, 0)):
    print(f'== resource {rid}, memory map {m}'); print('   ' + '\n   '.join(run(rid, m)))
