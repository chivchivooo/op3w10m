"""Worker threads, removal with a UFS hook still running, image lifetime, bus timeouts."""
from test_cancel_race import *
from collections import Counter,deque
from unicorn import UC_HOOK_MEM_READ,UC_HOOK_MEM_WRITE
from capstone import Cs,CS_ARCH_ARM,CS_MODE_THUMB
IMAGE=SYS; MAP=SYS.with_suffix('.map')
class Extended(Rig):
 def __init__(self):
  super().__init__(IMAGE,MAP)
  self.worker=0xdead;self.obj=0x900000;self.create_error=0;self.ref_error=0;self.inside_orig=False
  self.imports[STUB+0x1000]='MINIPORT'
  self.owned=set()
 def hook(self,u,a,n,_):
  r=[u.reg_read(g) for g in REGS];sp=u.reg_read(UC_ARM_REG_SP);name=self.imports.get(a)
  if name=='PsCreateSystemThread':
   assert r[1]==0x100000 and tuple(self.get(r[2]+4*i) for i in range(6))==(24,0,0,0x200,0,0)
   assert self.get(sp+4)&1;self.log('create',self.worker)
   if not self.create_error:self.put(r[0],self.worker);self.owned.add(self.worker)
   self.ret(self.create_error)
  elif name=='ObReferenceObjectByHandle':
   assert r[0]==self.worker and r[1]==0x100000
   self.log('ref',r[0],self.ref_error)
   if not self.ref_error:self.put(self.get(sp),self.obj);self.owned.add(self.obj)
   self.ret(self.ref_error)
  elif name in ('ObfDereferenceObject','ZwClose'):
   assert r[0] in self.owned and r[0] in self.worker_signals
   self.owned.remove(r[0]);super().hook(u,a,n,_)
  elif name=='KeGetCurrentIrql':self.ret(0)
  elif name=='HidRegisterMinidriver':pass # answered by the scenario
  elif name in ('KeEnterGuardedRegion','KeLeaveGuardedRegion'):self.trace.append(name[2:7].lower());self.ret()
  elif name=='KeReadStateEvent':assert r[0]==self.spb[0];self.trace.append('state');self.ret(self.spb[2])
  elif name=='IoCancelIrp':assert r[0]==self.spb[1] and self.trace==['enter','state'];self.trace.append('cancel');self.ret(1)
  elif name=='MINIPORT':
   if not self.inside_orig:
    self.inside_orig=True;self.log('miniport_enter');self.yield_here('miniport_running')
   else:
    # external original callback returns after miniature PnP has forwarded removal
    self.log('miniport_exit');self.ret(0x87654321)
  elif name=='IofCompleteRequest' and self.pause=='producer_complete' and r[0]==READ:
   super().hook(u,a,n,_);self.yield_here('completed_not_released')
  else:super().hook(u,a,n,_)

def tests():
 total=Counter()
 def check(name,c):
  assert c,name;total[name]+=1
 # Each of the 3 actual worker members, including retained handle when object
 # reference acquisition fails and no success signal yet. Test duplicate start.
 for ind,e in enumerate(['op3_poll_thread','op3_fpc_thread','op3_ufs_thread']):
  m=Extended();ext=(D+868,D+876,m.symbols['g_ufs']+48)[ind]
  for createerr,referr in [(0,0),(0,0xc0000008),(0xc000009a,0)]:
   m=Extended();m.create_error=createerr;m.ref_error=referr
   check('worker_create',m.run('setup','op3_worker_start',(ext,m.symbols[e]|1,D))==('done',createerr))
   if createerr:
    check('worker_create_failure_no_lifetime',m.get(ext)==m.get(ext+4)==0 and not m.owned);continue
   check('worker_retain_handle',m.get(ext)==m.worker and m.get(ext+4)==(0 if referr else m.obj))
   check('worker_duplicate_start',m.run('setup','op3_worker_start',(ext,m.symbols[e]|1,D))==('done',0xc000009d))
   m.wait_status[m.worker]=deque([0x102,0x101,0xc0000008])
   if not referr:m.wait_status[m.obj]=deque([0x102,0x101,0xc0000008])
   state,_=m.run('setup','op3_worker_join',(ext,))
   # Neither any timeout nor error nor alert may release a reference.
   check('worker_no_completion_retains_handle',state=='wait' and m.get(ext)==m.worker and m.worker in m.owned)
   m.worker_signals.update(m.owned)
   check('worker_signal_release',m.run('setup')[0]=='done' and m.get(ext)==m.get(ext+4)==0 and not m.owned)
   check('worker_duplicate_join',m.run('setup','op3_worker_join',(ext,))[0]=='done' and not m.owned)
 # REMOVE/STOP/SURPRISE with all 3 retained thread handles and no object reference.
 for mn in [2,4,0x17]:
  m=Extended();slots=(D+868,D+876,m.symbols['g_ufs']+48)
  m.u.mem_write(PSL+1,bytes([mn]))
  for i,s in enumerate(slots):m.put(s,0x200+i);m.owned.add(0x200+i)
  p=m.run('pnp','op3_pnp',(FDO,PNP))
  check('pnp_blocks_unterminated',p[0]=='wait' and not any(e[1]=='unmap' for e in m.events))
  for i,s in enumerate(slots):
   assert m.get(s)==0x200+i
   m.worker_signals.add(0x200+i);p=m.run('pnp')
   check('worker_close_after_signal',m.get(s)==0 and m.get(s+4)==0)
   if i<2:check('pnp_wait_for_each_worker',p[0]=='wait' and not any(e[1]=='unmap' for e in m.events))
  check('pnp_forward_only_after_all_workers',p[0]=='done' and not m.owned and m.get(STOP)==1)
  check('off_gate_rejects_new_read',m.run('setup','op3_internal_ioctl',(FDO,READ))==('done',0xc000009d))
 # Producer takes queued IRP, normal IO completion resubmits new one.
 m=Extended()
 assert m.run('setup','op3_internal_ioctl',(FDO,READ))==('done',0x103)
 report=D+0x3800; m.u.mem_write(report,b'\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a')
 m.pause='producer_complete'
 # CPU 1 (called cancel argument here just to use separate saved register context)
 result=m.run('cancel','op3_push_reports',(D,report,1))
 check('producer_claims_pending_before_complete',result[0]=='completed_not_released' and m.get(PENDING)==1 and m.get(READ+56)==0)
 check('producer_copies_hid_report',bytes(m.u.mem_read(BUF,10))==bytes(range(1,11)))
 # Resubmission during completion can create a new pending operation. The old
 # callback still has its unit, so drained must stay unsignalled after it returns.
 READ2=READ+0x80;SL2=RSL+0x80
 m.put(READ2+96,SL2);m.put(READ2+60,BUF);m.put(SL2+16,0xB000B);m.put(SL2+8,10)
 check('reentrant_submission_acquires_unit',m.run('setup','op3_internal_ioctl',(FDO,READ2))==('done',0x103) and m.get(PENDING)==2)
 m.pause=None
 check('first_complete_not_drained',m.run('cancel')[0]=='done' and m.get(PENDING)==1 and DRAIN not in m.signal)
 # STOP owns second uncancelled request, completes exactly once and drains.
 check('stop_owns_leftover_once',m.run('pnp','op3_pnp',(FDO,PNP))[0]=='done' and m.get(PENDING)==0 and len(m.completed)==2 and m.completed[1][0]==READ2)
 # A UFS hook is inside the miniport on another CPU while REMOVE runs to the end. The hooks stay in the
 # table, the image stays loaded, and the late return touches nothing that REMOVE released.
 for name in ('hib_io','hib_reset','hib_adapter','hib_unit','hib_isr'):
  m=Extended();g=m.symbols['g_hib'];tbl=D+0x4500;names=['hib_io','hib_reset','hib_adapter','hib_unit','hib_isr']
  m.put(g,tbl)
  for i,offset in enumerate([0x0c,0x18,0x4c,0x7c,0x10]):
   m.put(g+4+i*4,STUB+0x1001);m.put(tbl+offset,m.symbols[names[i]]|1)
  table=bytes(m.u.mem_read(tbl,0x80))
  check('ufs_hook_inflight',m.run('cancel',name,(1,2,3,4))[0]=='miniport_running')
  check('ufs_remove_finishes',m.run('pnp','op3_pnp',(FDO,PNP))[0]=='done' and m.removed)
  check('ufs_hooks_left_in_place',bytes(m.u.mem_read(tbl,0x80))==table)
  touched=[]
  m.u.hook_add(UC_HOOK_MEM_READ|UC_HOOK_MEM_WRITE,lambda u,t,a,n,v,_:touched.append(a) if D<=a<D+0x4000 else None)
  check('ufs_late_return_clean',m.run('cancel')==('done',0x87654321) and not touched and m.get(g+40)==0)
 # DriverEntry: hidclass installs its own unload routine; ours must be gone afterwards, unless it failed.
 for rc in (0,0xc000009a):
  m=Extended();drv=D+0x5000;m.put(drv+0x18,D+0x5100)
  def reg(u,a,n,_,m=m,rc=rc):
   if m.imports.get(a)=='HidRegisterMinidriver':m.put(drv+0x34,0x25719);m.ret(rc)
  m.u.hook_add(UC_HOOK_CODE,reg)
  check('driver_entry_result',m.run('setup','DriverEntry',(drv,D+0x5200))==('done',rc))
  check('image_never_unloads_once_registered',(m.get(drv+0x34)==0)==(rc==0))
 # SPB timeout: cancel only while the event proves that the IRP has not been freed.
 for finished in (0,1):
  m=Extended();ev=D+0x5300;to=D+0x5310;irp=D+0x5400;m.trace=[]
  m.wait_status[ev]=deque([0x102,0]);m.spb=(ev,irp,finished)
  check('spb_wait_returns',m.run('setup','op3_spb_wait',(irp,ev,to))[0]=='done')
  want=['enter','state']+([] if finished else ['cancel'])+['leave']
  check('spb_cancel_only_if_alive',m.trace==want and [e[1] for e in m.events].count('wait')==2)
 m=Extended();ev=D+0x5300;m.trace=[];m.spb=(ev,0,0);m.signal.add(ev)
 check('spb_no_timeout_no_cancel',m.run('setup','op3_spb_wait',(D+0x5400,ev,D+0x5310))[0]=='done' and not m.trace)
 return dict(total=sum(total.values()),checks=dict(total),sha256=hashlib.sha256(IMAGE.read_bytes()).hexdigest())
if __name__=='__main__':print(json.dumps(tests(),indent=2))
