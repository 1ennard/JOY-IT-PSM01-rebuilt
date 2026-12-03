import struct,sys
from unicorn import *
from unicorn.arm_const import *
FW=sys.argv[1]; BASE=0x08007800
d=open(FW,'rb').read()
def mk():
    mu=Uc(UC_ARCH_ARM,UC_MODE_THUMB|UC_MODE_MCLASS)
    mu.mem_map(0x08000000,0x40000); mu.mem_write(BASE,d)
    mu.mem_map(0x20000000,0x10000)
    mu.mem_map(0x40000000,0x30000)
    return mu
def call(fn,*args):
    mu=mk()
    for i,a in enumerate(args[:4]): mu.reg_write([UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3][i],a&0xffffffff)
    mu.reg_write(UC_ARM_REG_SP,0x2000f000)
    mu.reg_write(UC_ARM_REG_LR,0x08000001)
    mu.mem_write(0x08000000,b'\xfe\xe7')
    mu.emu_start(fn|1,0x08000000,count=200000)
    return mu.reg_read(UC_ARM_REG_R0),mu.reg_read(UC_ARM_REG_R1),mu
f2i=lambda f:struct.unpack('<I',struct.pack('<f',f))[0]
i2f=lambda i:struct.unpack('<f',struct.pack('<I',i&0xffffffff))[0]
def d2i(x): v=struct.unpack('<Q',struct.pack('<d',x))[0]; return v&0xffffffff, v>>32
def i2d(lo,hi): return struct.unpack('<d',struct.pack('<Q',lo|(hi<<32)))[0]
if __name__=='__main__':
    a,b=f2i(6.0),f2i(1.5)
    for fn in [0x801e295,0x801e2fd,0x801defd,0x801e1fd,0x801e15d,0x801d425,0x801d601,0x801d9b1,0x801da51]:
        try:
            r0,r1,mu=call(fn,a,b)
            print(hex(fn),'f(6.0,1.5) -> r0=%#x (%g)  r1=%#x apsr=%#x'%(r0,i2f(r0),r1,mu.reg_read(UC_ARM_REG_APSR)>>28))
        except Exception as e: print(hex(fn),'err',e)
    # integer inputs
    for fn in [0x801d9b1,0x801e1fd]:
        r0,r1,mu=call(fn,1234,0); print(hex(fn),'f(1234) r0=%#x r1=%#x  asdouble=%g asfloat=%g'%(r0,r1,i2d(r0,r1),i2f(r0)))
    lo,hi=d2i(3.3); lo2,hi2=d2i(2.0)
    for fn in [0x801da51,0x801d601,0x801d425]:
        r0,r1,mu=call(fn,lo,hi,lo2,hi2); print(hex(fn),'d(3.3,2.0) r0=%#x r1=%#x asdouble=%g asfloat=%g'%(r0,r1,i2d(r0,r1),i2f(r0)))
    r0,r1,mu=call(0x801e295,f2i(1.0),f2i(2.0)); print('cmp(1,2) apsr',hex(mu.reg_read(UC_ARM_REG_APSR)>>28))
    r0,r1,mu=call(0x801e295,f2i(3.0),f2i(2.0)); print('cmp(3,2) apsr',hex(mu.reg_read(UC_ARM_REG_APSR)>>28))
