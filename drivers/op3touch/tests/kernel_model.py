"""Loader and model of the kernel, the power bus and the registry for the emulator tests."""
from pathlib import Path
import struct,re,hashlib,json
import pefile,capstone
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE,UC_HOOK_MEM_WRITE
from unicorn.arm_const import *
import os
SYS=Path(os.environ.get('OP3TOUCH_SYS',Path(__file__).resolve().parents[1]/'op3touch.sys')).resolve()
R=Path(__file__).resolve().parents[1];P=SYS
pe=pefile.PE(str(P));base=pe.OPTIONAL_HEADER.ImageBase
symbols={m[1]:int(m[2],16) for m in re.finditer(r'^\s*\d+:\w+\s+(\w+)\s+(\w+)\s+op3touch.obj', SYS.with_suffix('.map').read_text(),re.M)}
md=capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_THUMB);md.detail=True
def dis(name,n=0x200):
 return list(md.disasm(pe.get_data(symbols[name]-base,n),symbols[name]))
def ctx_offsets():
 layout=SYS.with_suffix('.layout').read_text()
 def field(name):return int(re.search(r'^\s*(\d+) \|\s*'+name+r'$',layout,re.M)[1])
 # ARM compiler's own record layout, checked independently of test struct packing.
 sc=field('OP3_TRISTATE_SLIDER_CTX slider'); obj=field('OP3_WORKER fpc_worker');key=0
 return sc,obj,key
SC,OBJ,KEY=ctx_offsets();D=0x400000;STACK=0x500000;STUB=0x600000;END=STUB+0x800;OBS=[0x700000,0x701000,0x702000]
RGS=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
class Native:
 def __init__(self):
  u=Uc(UC_ARCH_ARM,UC_MODE_THUMB);self.u=u
  u.mem_map(base,(pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095);u.mem_write(base,bytes(pe.get_memory_mapped_image()))
  for a,n in [(D,0x10000),(STACK,0x10000),(STUB,0x1000),(OBS[0],0x3000)]:u.mem_map(a,n)
  self.put(D+SC,OBS[0]);self.put(D+SC+4,OBS[1]);self.put(D+SC+8,OBS[2]);u.mem_write(D+SC+0x12,b'\x01');self.put(D+OBJ,42)
  self.now=20000000;self.raw=6;self.failread=False;self.disabled=False;self.failcreate=False;self.existing=False;self.failset=False;self.events=[];self.cmds=[];self.logs=[];self.hooks={}
  for dll in pe.DIRECTORY_ENTRY_IMPORT:
   for e in dll.imports:
    a=STUB+4*len(self.hooks);self.hooks[a]=e.name.decode();self.put(e.address,a|1)
  u.hook_add(UC_HOOK_CODE,self.hook);u.hook_add(UC_HOOK_MEM_WRITE,self.mmio,begin=OBS[0],end=OBS[-1]+0xfff)
 def put(self,a,v):self.u.mem_write(a,struct.pack('<I',v))
 def get(self,a):return struct.unpack('<I',self.u.mem_read(a,4))[0]
 def utf(self,a,n=None):
  if n is not None:return bytes(self.u.mem_read(a,n)).decode('utf-16le')
  b=bytearray()
  for i in range(256):
   x=self.u.mem_read(a+i*2,2)
   if x==b'\0\0':return b.decode('utf-16le')
   b.extend(x)
  raise AssertionError('missing NUL')
 def us(self,a):return self.utf(self.get(a+4),struct.unpack('<H',self.u.mem_read(a,2))[0])
 def mmio(self,u,access,a,size,v,_):
  assert a in OBS and size==4 and (v>>27)==1 and (v&15)==0,(hex(a),size,hex(v))
  i=OBS.index(a);reg=(v>>4)&255;assert reg in (0x46,8)
  self.cmds.append((i,reg));self.put(a+8,2 if self.failread else 1);self.put(a+0x18,((0 if self.disabled and i==1 else 0x80) if reg==0x46 else (self.raw>>i)&1))
 def ret(self,v=0):
  self.u.reg_write(UC_ARM_REG_R0,v);self.u.reg_write(UC_ARM_REG_PC,self.u.reg_read(UC_ARM_REG_LR)|1)
 def hook(self,u,a,n,_):
  if a==END:u.emu_stop();return
  r=[u.reg_read(g) for g in RGS];sp=u.reg_read(UC_ARM_REG_SP)
  if a==symbols['reg_log_dword']:
   self.logs.append((self.utf(r[0]),r[1]));self.ret();return
  name=self.hooks.get(a)
  if not name:return
  if name=='KeStallExecutionProcessor':assert r[0]==1;self.ret()
  elif name=='KeQueryInterruptTime':u.reg_write(UC_ARM_REG_R1,self.now>>32);self.ret(self.now&0xffffffff)
  elif name=='RtlInitUnicodeString':
   n=len(self.utf(r[1]).encode('utf-16le'));u.mem_write(r[0],struct.pack('<HHI',n,n+2,r[1]));self.ret()
  elif name=='ZwCreateKey':
   assert r[1]==0x10002 and r[3]==0 and self.get(r[2])==24 and self.get(r[2]+4)==0 and self.get(r[2]+12)==0x240
   assert self.us(self.get(r[2]+8)).lower().endswith(r'\op3touch\parameters\sliderbridgev1')
   assert self.get(sp+4)==1 and self.get(sp)==0
   self.events.append(('create',))
   if self.failcreate:self.ret(0xc0000022)
   else:self.put(r[0],123);self.put(self.get(sp+8),2 if self.existing else 1);self.ret()
  elif name=='ZwSetValueKey':
   assert r[0]==123 and self.us(r[1])=='Sample' and r[2]==0 and r[3]==3 and self.get(sp+4)==16
   magic,pos,t=struct.unpack('<IIQ',u.mem_read(self.get(sp),16));assert magic==0x31534c41 and 0<=pos<=3 and t==self.now
   self.events.append(('set',pos,t,self.failset));self.ret(0xc0000022 if self.failset else 0)
  elif name in ('ZwDeleteKey','ZwClose'):
   assert r[0]==123;self.events.append((name,));self.ret()
  else:raise AssertionError((name,r,hex(a)))
 def call(self,n):
  self.u.reg_write(UC_ARM_REG_R0,D);self.u.reg_write(UC_ARM_REG_SP,STACK+0xf000);self.u.reg_write(UC_ARM_REG_LR,END|1);self.u.emu_start(symbols[n]|1,0,count=1000000);return self.u.reg_read(UC_ARM_REG_PC)
 def sample(self,raw,fail=False,disabled=False,dt=2500000):
  self.raw=raw;self.failread=fail;self.disabled=disabled;self.now+=dt;self.call('op3_slider_bridge_tick')
 def positions(self):return [e[1] for e in self.events if e[0]=='set']

