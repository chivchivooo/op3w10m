"""Two processors, one memory: a read is cancelled on one while the device is removed on the other."""
import os
from pathlib import Path
import struct,hashlib,sys,re,json,collections
import pefile
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE
from unicorn.arm_const import *
SYS=Path(os.environ.get('OP3TOUCH_SYS',Path(__file__).resolve().parents[1]/'op3touch.sys')).resolve()
D=0x400000;STACK=0x500000;STUB=0x600000;END=STUB+0x2000
LOCK=D+336;PENDING=D+380;DRAIN=D+384;STOP=D+884
FDO=D+0x2000;EXT=D+0x2100;READ=D+0x2200;RSL=D+0x2340;PNP=D+0x2500;PSL=D+0x2600;LOW=D+0x2800;BUF=D+0x3000
REGS=(UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3)
U32=lambda n:struct.pack('<I',n)
class Rig:
 def __init__(self,image,maps):
  p=pefile.PE(str(image));self.pe=p;self.base=p.OPTIONAL_HEADER.ImageBase
  self.u=u=Uc(UC_ARCH_ARM,UC_MODE_THUMB)
  u.mem_map(self.base,(p.OPTIONAL_HEADER.SizeOfImage+4095)&~4095);u.mem_write(self.base,bytes(p.get_memory_mapped_image()))
  for a,n in [(D,0x10000),(STACK,0x20000),(STUB,0x4000)]:u.mem_map(a,n)
  self.symbols={m[1]:int(m[2],16) for m in re.finditer(r'^\s*\d+:\w+\s+(\w+)\s+(\w+)\s+op3touch.obj',maps.read_text(),re.M)}
  self.imports={};self.events=[];self.signal={DRAIN};self.locks={};self.vcpu='setup'
  self.pause=None;self.stop=None;self.removed=False
  self.wait_status={};self.worker_signals=set();self.completed=[];self.wrong=[];self.ctx={}
  for dll in p.DIRECTORY_ENTRY_IMPORT:
   for s in dll.imports:
    a=STUB+4*len(self.imports);self.imports[a]=s.name.decode();self.put(s.address,a|1)
  u.hook_add(UC_HOOK_CODE,self.hook)
  self.put(FDO+40,EXT);self.put(EXT+4,LOW);self.put(EXT+8,D)
  self.put(READ+96,RSL);self.put(READ+60,BUF);self.put(RSL+16,0xB000B);self.put(RSL+8,10)
  self.put(PNP+96,PSL);u.mem_write(PSL+1,b'\x02') # IRP_MN_REMOVE_DEVICE
  self.put(D+4,0x800000);self.put(D+16,4096);self.put(D+8,0x801000);self.put(D+20,4096)
 def get(self,a):return struct.unpack('<I',self.u.mem_read(a,4))[0]
 def put(self,a,n):self.u.mem_write(a,U32(n))
 def log(self,*args):self.events.append([self.vcpu,*args])
 def ret(self,v=0):
  u=self.u;u.reg_write(UC_ARM_REG_R0,v);u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR)|1)
 def yield_here(self,reason):
  self.stop=reason;self.u.emu_stop()
 def hook(self,u,a,n,_):
  if a==END:self.yield_here('done');return
  name=self.imports.get(a)
  if a==self.symbols['reg_log_dword']:self.ret();return
  if not name:return
  r=[u.reg_read(g) for g in REGS];sp=u.reg_read(UC_ARM_REG_SP)
  if name=='KeAcquireSpinLockRaiseToDpc':
   if r[0] in self.locks:
    self.log('blocked_lock',r[0]);self.yield_here('spin');return
   if self.removed and r[0]==LOCK:self.wrong.append('acquire freed device lock')
   self.locks[r[0]]=self.vcpu;self.log('acquire',r[0]);self.ret(0)
  elif name=='KeReleaseSpinLock':
   assert self.locks.pop(r[0])==self.vcpu
   if self.removed and r[0]==LOCK:self.wrong.append('release freed device lock')
   self.log('release',r[0]);self.ret()
  elif name=='IoAcquireCancelSpinLock':
   self.put(r[0],0);self.ret(0)
  elif name=='IoReleaseCancelSpinLock':self.ret()
  elif name=='KeClearEvent':self.signal.discard(r[0]);self.log('clear',r[0]);self.ret()
  elif name=='KeSetEvent':
   self.signal.add(r[0]);self.log('signal',r[0]);self.ret()
   if r[0]==DRAIN and self.vcpu=='cancel' and self.pause=='drained':
    assert self.locks.get(LOCK)=='cancel'; self.yield_here('drained_signaled')
  elif name in ('KeWaitForSingleObject','ZwWaitForSingleObject'):
   k=r[0];self.log('wait',k)
   seq=self.wait_status.get(k)
   if seq: self.ret(seq.popleft())
   elif k not in self.signal and k not in self.worker_signals:
    self.yield_here('wait');return
   else:self.ret(0)
  elif name=='IofCompleteRequest':
   self.completed.append((r[0],self.get(r[0]+24),self.get(PENDING)))
   self.log('complete',r[0],self.get(PENDING));self.ret()
  elif name=='MmUnmapIoSpace':
   self.log('unmap',r[0]);self.ret()
  elif name=='IofCallDriver':
   assert r[:2]==[LOW,PNP]
   self.log('lower_remove');self.removed=True;self.ret(0)
  elif name in ('KeCancelTimer','KeReleaseMutex','KeLeaveCriticalRegion','KeEnterCriticalRegion'):self.ret(0)
  elif name in ('ObfDereferenceObject','ZwClose'):
   self.log(name,r[0]);self.ret(0)
  elif name=='PoUnregisterPowerSettingCallback':
   self.log('unreg',r[0]);self.ret(0)
  elif name=='KeDelayExecutionThread':self.ret(0)
  else:raise AssertionError((name,r,hex(a),self.vcpu))
 def run(self,cpu,name=None,args=()):
  u=self.u;self.vcpu=cpu;self.stop=None
  if name is not None:
   for g,v in zip(REGS,(*args,0,0,0,0)):u.reg_write(g,v)
   u.reg_write(UC_ARM_REG_SP,STACK+{'setup':0x5000,'pnp':0xc000,'cancel':0x17000}[cpu])
   u.reg_write(UC_ARM_REG_LR,END|1)
   pc=self.symbols[name]
  else:
   u.context_restore(self.ctx[cpu]);pc=u.reg_read(UC_ARM_REG_PC)
  u.emu_start(pc|1,0,count=2000000)
  self.ctx[cpu]=u.context_save()
  return self.stop,u.reg_read(UC_ARM_REG_R0)
 def queued_cancel_remove(self):
  assert self.run('setup','op3_internal_ioctl',(FDO,READ))==('done',0x103)
  assert self.get(PENDING)==1 and DRAIN not in self.signal
  # IoCancelIrp has set Cancel and taken CancelRoutine ownership, before invoking callback.
  self.u.mem_write(READ+36,b'\x01');self.put(READ+56,0)
  p1=self.run('pnp','op3_pnp',(FDO,PNP));assert p1[0]=='wait',(p1,self.events)
  assert not self.removed and LOCK not in self.locks
  self.pause='drained'
  c1=self.run('cancel','op3_cancel_read',(FDO,READ));assert c1[0]=='drained_signaled',(c1,self.events)
  assert self.locks.get(LOCK)=='cancel' and self.get(PENDING)==0
  p2=self.run('pnp')
  if p2[0]=='spin':
   assert not self.removed
   assert self.run('cancel')[0]=='done';assert self.run('pnp')[0]=='done'
   assert self.removed and not self.wrong
   return 'barrier_blocks_remove_until_cancel_releases_lock'
  assert p2[0]=='done' and self.removed
  assert self.locks.get(LOCK)=='cancel'
  assert self.run('cancel')[0]=='done'
  assert self.wrong==['release freed device lock']
  return 'reproduced_remove_before_last_device_access'

if __name__=='__main__':
 m=Rig(SYS,SYS.with_suffix('.map'));r=m.queued_cancel_remove()
 assert r=='barrier_blocks_remove_until_cancel_releases_lock' and not m.wrong
 print('cancel against remove: passed')
