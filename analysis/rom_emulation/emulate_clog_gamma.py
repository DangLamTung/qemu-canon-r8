"""Runs Canon's 0xE0B313A8, which loads the CLog3 gamma rows, on ROM data with a blank develop struct.

usage: python3 emulate_clog_gamma.py ROM1.BIN RAM_DUMP.BIN
ROM1.BIN = main ROM of 1.5.0 (base 0xE0000000), RAM_DUMP.BIN = RAM from 0x4000. Needs unicorn.
Only Canon's ROM code runs; logging and locks are skipped. No hardware is modelled.
"""
import struct, sys
from unicorn import *; from unicorn.arm_const import *
d=open(sys.argv[1],'rb').read()
r=open(sys.argv[2],'rb').read()
def run(iso,mode=1,cs=0):
    u=Uc(UC_ARCH_ARM,UC_MODE_THUMB); u.mem_map(0xE0000000,(len(d)+0xfff)&~0xfff); u.mem_write(0xE0000000,d)
    u.mem_map(0,0x400000); u.mem_write(0x4000,r); u.mem_write(0x18444,d[0x232CCDC:0x232CCDC+0x7c])
    C,X,D=0x300000,0x310000,0x320000
    u.mem_write(C,b'\0'*0x1000);u.mem_write(X,b'\0'*0x1000);u.mem_write(D,b'\xEE'*0x8000)
    u.mem_write(C+0x13c,struct.pack('<II',mode,cs)); u.mem_write(C+0x160,struct.pack('<H',iso)); u.mem_write(C+0x166,struct.pack('<H',iso))
    u.reg_write(UC_ARM_REG_SP,0x3F0000)
    for x,v in ((UC_ARM_REG_R0,C),(UC_ARM_REG_R1,X),(UC_ARM_REG_R2,D),(UC_ARM_REG_LR,0x3FF001)): u.reg_write(x,v)
    log=[]
    def hook(uc,a,s,_):
        if a in(0xE086A8D8,0xE086C6BC,0xE086C5FC): log.append(hex(a)); uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        if a==0xE0839F3C: uc.reg_write(UC_ARM_REG_R0,0x380000); uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
    u.hook_add(UC_HOOK_CODE,hook)
    u.emu_start(0xE0B313A9,0x3FF000,count=400000)
    return bytes(u.mem_read(D,0x8000)),log
if __name__=='__main__':
    a,l=run(0x1400); print(l)
    i=0
    while i<0x8000:
        if a[i:i+4]!=b'\xEE'*4:
            j=i
            while a[j:j+4]!=b'\xEE'*4: j+=4
            w=struct.unpack('<%dI'%((j-i)//4),a[i:j]); print('+%X..%X'%(i,j),[hex(x) if x>4095 else x for x in w[:40]]); i=j
        else: i+=4
    for iso in (0xf00,0x1000,0x1100,0x1800,0x1900):
        b,_=run(iso); print(hex(iso),struct.unpack('<4I',b[0x7b0:0x7c0]), [hex(q) for q in range(0,0x8000,4) if b[q:q+4]!=a[q:q+4]][:1])
