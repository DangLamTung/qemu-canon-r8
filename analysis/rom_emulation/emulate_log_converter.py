"""Runs Canon's log/gamut converter 0xE0246248 (used by the displays) for several format pairs.

usage: python3 emulate_log_converter.py ROM1.BIN RAM_DUMP.BIN
ROM1.BIN = main ROM of 1.5.0 (base 0xE0000000), RAM_DUMP.BIN = RAM from 0x4000. Needs unicorn.
Only Canon's ROM code runs; logging and locks are skipped. No hardware is modelled.
"""
import struct, sys
from unicorn import *; from unicorn.arm_const import *
d=open(sys.argv[1],'rb').read()
r=open(sys.argv[2],'rb').read()
def run(i,o,va,iso=0xffff):
    u=Uc(UC_ARCH_ARM,UC_MODE_THUMB); u.mem_map(0xE0000000,(len(d)+0xfff)&~0xfff); u.mem_write(0xE0000000,d)
    u.mem_map(0,0x400000); u.mem_write(0x4000,r)
    A=0x300000
    u.mem_write(A,struct.pack('<3I',*i)); u.mem_write(A+16,struct.pack('<3I',*o)); u.mem_write(A+32,struct.pack('<IH',va,iso)); 
    u.reg_write(UC_ARM_REG_SP,0x3F0000); u.mem_write(0x3F0000,struct.pack('<I',A+0x200))
    for x,v in ((UC_ARM_REG_R0,A),(UC_ARM_REG_R1,A+16),(UC_ARM_REG_R2,A+32),(UC_ARM_REG_R3,A+64),(UC_ARM_REG_LR,0x3FF001)): u.reg_write(x,v)
    log=[]
    def hook(uc,a,s,_):
        if a in (0xE086C40C,0xE086C496,0xE086A8D8): 
            uc.reg_write(UC_ARM_REG_R0,0); uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        elif a==0xE086C5FC: log.append('ASSERT line %d'%uc.reg_read(UC_ARM_REG_R3)); uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        elif a==0xE0839F3C: uc.reg_write(UC_ARM_REG_R0,0x380000); uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        elif a==0xE086C6BC: uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        elif a==0xE0245270: log.append('ERRfmt')
    u.hook_add(UC_HOOK_CODE,hook)
    try: u.emu_start(0xE0246249,0x3FF000,count=200000)
    except UcError as e: return str(e),hex(u.reg_read(UC_ARM_REG_PC)),log
    return [hex(x) for x in struct.unpack('<13I',u.mem_read(A+64,52))],log
for nm,i,o,va in (('same CLog3',(3,3,5),(3,3,5),0),('CG->709 CLog3',(3,3,5),(1,3,5),0),('CG CLog3->709 sRGB',(3,3,5),(1,0,0),0),('709 CLog3->709 g0',(1,3,5),(1,0,0),0),('0 CLog3->sRGB',(0,3,5),(1,0,0),0),('same,VA1',(3,3,5),(3,3,5),1),('same,VA2',(3,3,5),(3,3,5),2),('same,VA5',(3,3,5),(3,3,5),5),('g0->CLog3',(0,0,0),(0,3,5),0),('2,g5->g3',(2,3,5),(2,3,3),0)):
    print(nm,i,o,va,run(i,o,va))
