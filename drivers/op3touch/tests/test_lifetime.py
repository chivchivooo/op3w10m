"""Threads, pending reads, stop and remove in the built driver, with failures at every step."""
from kernel_model import *
from collections import defaultdict,deque
import sys
T=D+868;F=D+876;U=symbols['g_ufs']+48;STOP=D+884;PEND=D+380;DRAIN=D+384
FDO=D+0x2000;EXT=D+0x2100;IRP=D+0x2200;SL=D+0x2340;NEXT=D+0x2500;BUF=D+0x3000
TIMEOUT=0x102;ALERTED=0x101;ERR=0xc0000008;NORES=0xc000009a;CANCELLED=0xc0000120;NOTCON=0xc000009d
H={T:111,F:112,U:113};O={T:0x100111,F:0x100112,U:0x100113}
class Lifetime(Native):
 def __init__(self):
  super().__init__();self.u.mem_write(D,bytes(0x10000)); self.calls=[]; self.create_error=0;self.ref_error=0;self.close_error=0; self.handle=111;self.object=0x100111
  self.waits=defaultdict(deque);self.default=defaultdict(int);self.signaled=set();self.ev=set();self.complete=[];self.plower=False;self.lower_event=0;self.cb_fail=0;self.unregister_done=set()
  self.put(FDO+40,EXT);self.put(EXT+4,NEXT);self.put(EXT+8,D);self.put(IRP+96,SL);self.put(IRP+60,BUF);self.ev.add(DRAIN)
  self.put(D+4,0x800000);self.put(D+16,4096);self.put(D+8,0x801000);self.put(D+20,4096)
 def timed(self,at,v=-20000000):assert struct.unpack('<q',self.u.mem_read(at,8))[0]==v
 def run(self,n,*args,count=2_000_000):
  for i,v in enumerate(args):self.u.reg_write(RGS[i],v)
  self.u.reg_write(UC_ARM_REG_SP,STACK+0xf000);self.u.reg_write(UC_ARM_REG_LR,END|1);self.u.emu_start(symbols[n]|1,0,count=count)
  return self.u.reg_read(UC_ARM_REG_PC)==END,self.u.reg_read(UC_ARM_REG_R0)
 def wait_return(self,key):
  v=self.waits[key].popleft() if self.waits[key] else self.default[key]
  self.calls.append(('wait',key,v));
  if v==0:self.signaled.add(key)
  return v
 def hook(self,u,a,n,_):
  if a==END:u.emu_stop();return
  name=self.hooks.get(a);r=[u.reg_read(g) for g in RGS];sp=u.reg_read(UC_ARM_REG_SP)
  if name=='PsCreateSystemThread':
   assert r[1]==0x100000 and r[3]==0
   assert tuple(self.get(r[2]+4*i) for i in range(6))==(24,0,0,0x200,0,0)
   assert self.get(sp)==0 and self.get(sp+4)&1 and self.get(sp+8)==D
   self.calls.append(('create',self.handle,self.get(sp+4)))
   if not self.create_error:self.put(r[0],self.handle)
   self.ret(self.create_error)
  elif name=='ObReferenceObjectByHandle':
   assert r==[self.handle,0x100000,0,0] and self.get(sp+4)==0
   self.put(self.get(sp),self.object if not self.ref_error else 0xDEADBEEF)
   self.calls.append(('ref',r[0],self.ref_error));self.ret(self.ref_error)
  elif name=='KeWaitForSingleObject':
   assert r[1:]==[0,0,0]; self.timed(self.get(sp));k=r[0];v=self.wait_return(k)
   if k==DRAIN and v==0:assert not self.get(PEND) or self.finish_late_cancel();self.ev.add(k)
   if self.plower and k==self.lower_event and v==0:self.put(IRP+24,CANCELLED)
   self.ret(v)
  elif name=='ZwWaitForSingleObject':
   assert r[1]==0;self.timed(r[2]);self.ret(self.wait_return(r[0]))
  elif name=='KeDelayExecutionThread':
   assert r[:2]==[0,0];self.timed(r[2],-1000000);self.calls.append(('backoff',));self.ret(0)
  elif name=='ObfDereferenceObject':
   k=r[0];assert k in self.signaled or any(k==o and h in self.signaled for h,o in zip(H.values(),O.values()))
   self.calls.append(('deref',k));self.ret()
  elif name=='ZwClose':
   k=r[0];assert k in self.signaled or any(k==h and o in self.signaled for h,o in zip(H.values(),O.values()))
   self.calls.append(('close',k));self.ret(self.close_error)
  elif name=='KeAcquireSpinLockRaiseToDpc':
   if ('wait',DRAIN,0) in self.calls:
    assert r[0]==D+336 and self.get(STOP)==1 and self.get(PEND)==0;self.calls.append(('barrier_acquire',r[0]))
   self.ret(0)
  elif name=='KeReleaseSpinLock':
   if ('barrier_acquire',r[0]) in self.calls:self.calls.append(('barrier_release',r[0]))
   self.ret()
  elif name=='KeSetEvent':
   self.ev.add(r[0]);self.calls.append(('setevent',r[0]));self.ret()
  elif name=='KeClearEvent':self.ev.discard(r[0]);self.calls.append(('clearevent',r[0]));self.ret()
  elif name=='KeInitializeEvent':
   if r[2]:self.ev.add(r[0])
   else:self.ev.discard(r[0])
   self.ret()
  elif name=='IoAcquireCancelSpinLock':self.put(r[0],0);self.ret()
  elif name=='IoReleaseCancelSpinLock':self.ret()
  elif name=='PoUnregisterPowerSettingCallback':
   assert r[0] in (0x1234,0x1235,0x1236)
   self.calls.append(('unregister',r[0],self.cb_fail));v=self.cb_fail;self.cb_fail=0
   if not v:self.unregister_done.add(r[0])
   self.ret(v)
  elif name=='IofCompleteRequest':
   self.complete.append((r[0],self.get(r[0]+24),self.get(PEND)));self.calls.append(('complete',r[0]));self.ret()
  elif name=='MmUnmapIoSpace':
   self.calls.append(('unmap',r[0]));self.ret()
  elif name=='IofCallDriver':
   assert r[:2]==[NEXT,IRP];self.calls.append(('forward',))
   if self.plower:
    self.lower_event=self.get(SL-40+36);assert self.get(SL-40+32)==symbols['op3_sync_complete']|1
    self.waits[self.lower_event].extend([TIMEOUT,ERR,0]);self.ret(0x103)
   else:
    assert self.get(IRP+96)==SL+40;self.ret(0)
  else:super().hook(u,a,n,_)
 def finish_late_cancel(self):
  assert self.get(PEND)==1 and self.pending_cancel
  # Other CPU's cancel completion is modelled here. Actual cancel routine is tested separately.
  self.calls.append(('late_cancel_finishes',));self.put(PEND,0);return True
 def read(self,irp=IRP,sl=SL):
  self.put(irp+96,sl);self.put(irp+60,BUF);self.put(sl+16,0xB000B);self.put(sl+8,10)
  return self.run('op3_internal_ioctl',FDO,irp)
 def pnp(self,mn,count=2_000_000):
  self.u.mem_write(SL+1,bytes([mn]));self.put(IRP+96,SL);return self.run('op3_pnp',FDO,IRP,count=count)
 def set_worker(self,w,ref=True):self.put(w,H[w]);self.put(w+4,O[w] if ref else 0)
 def check_closed(self,w):assert self.get(w)==0 and self.get(w+4)==0

def tests():
 N=0
 for w,en in ((T,'op3_poll_thread'),(F,'op3_fpc_thread'),(U,'op3_ufs_thread')):
  for failure in (0,NORES):
   for referr in (0,ERR):
    m=Lifetime();m.handle=H[w];m.object=O[w];m.create_error=failure;m.ref_error=referr
    done,rc=m.run('op3_worker_start',w,symbols[en]|1,D);assert done and rc==failure
    if failure:assert m.get(w)==0 and m.get(w+4)==0 and len(m.calls)==1
    else:
     assert m.get(w)==H[w] and m.get(w+4)==(0 if referr else O[w]);assert not any(c[0]=='close' for c in m.calls)
     # Duplicate start must not lose original handle.
     before=len(m.calls);assert m.run('op3_worker_start',w,symbols[en]|1,D)==(True,NOTCON);assert len(m.calls)==before
     if not referr:m.waits[O[w]].extend([ERR,ALERTED,TIMEOUT])
     m.waits[H[w]].extend([TIMEOUT,ERR,0]);assert m.run('op3_worker_join',w)[0];m.check_closed(w)
     close=[i for i,c in enumerate(m.calls) if c[0]=='close'];assert len(close)==1 and any(c[0]=='wait' and c[-1]==0 for c in m.calls[:close[0]])
     assert len([c for c in m.calls if c[0]=='deref'])==int(not referr)
     assert sum(c[0]=='backoff' for c in m.calls)==2
     assert m.run('op3_worker_join',w)[0] and len([c for c in m.calls if c[0]=='close'])==1
    N+=1
 # No object ref and never any successful wait -> no release, no return.
 m=Lifetime();m.set_worker(F,False);m.default[H[F]]=TIMEOUT
 assert not m.run('op3_worker_join',F,count=20000)[0];assert m.get(F)==H[F] and not any(c[0] in ('close','deref') for c in m.calls);N+=1
 # Object already signalled: handle retained until then; no fallback necessary.
 m=Lifetime();m.set_worker(T,True);assert m.run('op3_worker_join',T)[0];assert ('wait',H[T],0) not in m.calls;m.check_closed(T);N+=1
 # Real queue and cancel callbacks (one unit held across completion).
 m=Lifetime();assert m.read()==(True,0x103);assert m.get(PEND)==1 and DRAIN not in m.ev
 m.u.mem_write(IRP+36,b'\x01');m.put(IRP+56,0)
 assert m.run('op3_cancel_read',FDO,IRP)[0];assert m.complete==[(IRP,CANCELLED,1)] and m.get(PEND)==0 and DRAIN in m.ev;N+=1
 # READ with stop already asserted returns failure without queueing or changing drain.
 m=Lifetime();m.put(STOP,1);assert m.read()==(True,NOTCON);assert m.get(PEND)==0 and m.complete==[(IRP,NOTCON,0)];N+=1
 # Real STOP/REMOVE/SURPRISE: 3 workers, optional callback, pending IRP.
 for mn in (2,4,0x17):
  m=Lifetime();m.set_worker(T,True);m.set_worker(F,False);m.set_worker(U,False);m.put(D+864,0x1234);m.put(symbols['g_ufs']+40,0x1235);m.put(symbols['g_ufs']+72,0x802000)
  m.cb_fail=ERR;m.waits[O[T]].extend([TIMEOUT]);m.waits[H[T]].extend([0]);m.waits[H[F]].extend([ALERTED,TIMEOUT,0]);m.waits[H[U]].extend([ERR,TIMEOUT,0]);m.waits[DRAIN].extend([TIMEOUT,0]);
  # Pending read IRP distinct from PnP IRP.
  assert m.read(IRP+0x80,SL+0x80)==(True,0x103)
  assert m.pnp(mn)==(True,0);assert m.get(STOP)==1 and m.get(PEND)==0
  for w in H:m.check_closed(w)
  events=m.calls;assert events[-1]==('forward',);close=max(i for i,c in enumerate(events) if c[0]=='close');unmap=min(i for i,c in enumerate(events) if c[0]=='unmap');assert close<unmap and events.index(('wait',DRAIN,0)) < events.index(('barrier_acquire',D+336)) < events.index(('barrier_release',D+336)) < unmap
  assert set(m.unregister_done)=={0x1234,0x1235};assert m.complete==[(IRP+0x80,NOTCON,1)]
  assert ('wait',DRAIN,0) in events and max(i for i,c in enumerate(events) if c==('wait',DRAIN,0)) < [i for i,c in enumerate(events) if c==('unmap',0x800000)][0];N+=1
 # Canceled pending read whose cancel routine owns IRP but hasn't completed yet: delay teardown.
 m=Lifetime();m.set_worker(F,False);late=IRP+0x80;assert m.read(late,SL+0x80)==(True,0x103);m.u.mem_write(late+36,b'\x01');m.put(late+56,0);m.pending_cancel=True;m.waits[DRAIN].extend([TIMEOUT,0]);
 assert m.pnp(2)==(True,0);assert ('late_cancel_finishes',) in m.calls and not m.complete and m.get(PEND)==0;midx=m.calls.index(('late_cancel_finishes',));assert all(c[0]!='unmap' for c in m.calls[:midx]);assert midx<m.calls.index(('barrier_release',D+336))<next(i for i,c in enumerate(m.calls) if c[0]=='unmap');N+=1
 # Forced permanent FPC join failure under REAL REMOVE entry: no unmap or lower remove.
 m=Lifetime();m.set_worker(T,True);m.set_worker(F,False);m.default[H[F]]=ERR;assert not m.pnp(2,count=20000)[0];assert m.get(F)==H[F] and not any(c[0] in ('unmap','forward') for c in m.calls);N+=1
 # Lower PnP START pending cancellation: preserve caller IRP/event through failed wait and propagate cancellation.
 m=Lifetime();m.plower=True;assert m.pnp(0)==(True,CANCELLED);assert m.complete==[(IRP,CANCELLED,0)];assert sum(c[0]=='wait' for c in m.calls)==3;N+=1
 return N
if __name__=='__main__':print(f'{tests()} native lifetime/PNP fault scenarios passed SHA256={hashlib.sha256(P.read_bytes()).hexdigest()}')
