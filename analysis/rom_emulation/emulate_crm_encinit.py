"""Runs Canon's own ROM code (codec -> sequence id E088263A, then algsmgrEncInit E0882946 -> E08903C4)
on a CRM job built like EDW / Canon's unit test, and reports which Canon check stops it.
Logging and semaphores are skipped, the RAM divide helper is replaced. No hardware is modelled: 'all checks passed'
means only that Canon's code got as far as its first encoder register write.
Usage: python3 emulate_crm_encinit.py ROM1.BIN"""
import struct, sys
from unicorn import *; from unicorn.arm_const import *
ROM=sys.argv[1]
b=open(ROM,'rb').read(0x2000000)
R=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
def run(codec,bpp,rate,fps,w=3760,h=2116,stride=5640,w30=0):
    u=Uc(UC_ARCH_ARM,UC_MODE_THUMB); u.mem_map(0xE0000000,0x2000000); u.mem_write(0xE0000000,b); u.mem_map(0,0x400000)
    res=[]; seen=[]
    def ret(v=0): u.reg_write(R[0],v); u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
    def hook(uc,a,s,d):
        rd=lambda i:uc.reg_read(R[i])
        if a in(0xE086A8D8,0xE0817EDE): ret()
        elif a==0xE088237C: ret()
        elif a==0xE088279E: ret()
        elif a==0xE0772638: # unsigned divide, lives in RAM on the camera
            q,m=divmod(rd(0),max(rd(1),1)); u.reg_write(R[1],m); ret(q)
        elif a==0xE086C5FC: res.append('ASSERT AlgsMgr line 0x%X'%rd(3)); uc.emu_stop()
        elif a==0xE086C690: res.append('ASSERT CRaw line 0x%X'%rd(2)); uc.emu_stop()
        elif a in(0xE086C40C,0xE086C496): ret()
        elif a==0xE088F100: seen.append(1)
    u.hook_add(UC_HOOK_CODE,hook)
    ALGS,JOB,DESC,LIB=0x100000,0x110000,0x111000,0x120000
    u.hook_add(UC_HOOK_MEM_WRITE_UNMAPPED,lambda uc,t,a,n,v,d:(res.append('all checks passed, first hardware register write %08X at %08X'%(a,uc.reg_read(UC_ARM_REG_PC))),uc.emu_stop()) and False)
    w32=lambda a,*v:u.mem_write(a,struct.pack('<%dI'%len(v),*v))
    w32(DESC,codec,w,h,0,0,bpp,0,0,stride,0,rate,fps,w30)
    w32(JOB+8,DESC); w32(JOB+0x18,1); w32(JOB+0x24,1)
    w32(0x2BEC4,LIB); w32(0x2BEC8,LIB+0x800); w32(LIB+0x14,0x140000); w32(LIB+0x20,0x150000); w32(LIB+0x28,0x160000)
    def call(fn,args,stack=()):
        sp=0x3F0000; u.reg_write(UC_ARM_REG_SP,sp); u.reg_write(UC_ARM_REG_LR,0x1001)
        w32(sp,*(list(stack)+[0]))
        for r,v in zip(R,args): u.reg_write(r,v)
        u.emu_start(fn|1,0x1000,count=200000)
    call(0xE088263A,(1,codec,JOB+0x1C,0x130000),(JOB+0x2C,))
    if res: return 'seq',res[0]
    seq=struct.unpack('<I',u.mem_read(JOB+0x2C,4))[0]; typ=struct.unpack('<I',u.mem_read(0x130000,4))[0]
    try: call(0xE0882946,(ALGS,typ,JOB))
    except UcError as e: res or res.append('EMU %s pc=%08X'%(e,u.reg_read(UC_ARM_REG_PC)))
    return 'seq 0x%X'%seq,(res or ['all checks passed' if seen and u.reg_read(UC_ARM_REG_PC)==0x1000 else 'did not finish pc=%08X'%u.reg_read(UC_ARM_REG_PC)])[0]
if __name__=='__main__':
    for name,a in(("Canon unit test (mrunagsrec): 0x10 12b rate 0",(0x10,12,0,5994,5472,2886,5648)),
      ("bisect runs:   0x12 12b 900",(0x12,12,900,2500)),("               0x12 14b 900",(0x12,14,900,2500)),
      ("               0x12 14b 900, word12=1",(0x12,14,900,2500,3760,2116,5640,1)),
      ("               0x12 12b 900, word12=1",(0x12,12,900,2500,3760,2116,5640,1)),
      ("               0x10 12b 900",(0x10,12,900,2500)),("               0x10 14b 900",(0x10,14,900,2500)),
      ("low rate:      0x10 12b 250",(0x10,12,250,2500)),("               0x10 12b 344",(0x10,12,344,2500)),
      ("not in table:  0x10 12b 300",(0x10,12,300,2500))):
        print('%-48s'%name,*run(*a))
