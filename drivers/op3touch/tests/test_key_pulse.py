"""Key press -> motor pulse in the built driver. The kernel and the vibrator driver are modelled."""
import re
from kernel_model import *
lay=SYS.with_suffix('.layout').read_text()
def off(n):return int(re.search(r'^\s*(\d+) \|\s*'+n+r'$',lay,re.M)[1])
PULSE,FILE,S1302,ENABLE,LAST,DISP,STOP=[off(n) for n in('volatile ULONG key_pulse','PVOID motor_file','UCHAR s1302_keys','volatile ULONG key_enable','UCHAR key_last','volatile ULONG display_on','volatile ULONG stop_flag')]
STRENGTH=int(re.search(r'KEY_PULSE_STRENGTH\s+(\d+)U',(R/'op3_key_haptics.inc.c').read_text())[1]);assert 0<STRENGTH<=100
MS=10000;FO,DEV=0xF0F0,0x480000
class K(Native):
 def __init__(s,pending=False):
  super().__init__();s.u.mem_map(DEV,0x10000);s.u.mem_write(D,bytes(0x4000));s.next=DEV+0x100;s.pending=pending
  s.now=400_000_000;s.on=None;s.pulses=[];s.refs=0;s.pool=0;s.fail=set();s.ring=True;s.reports=[];s.script=[];s.sleeps=0;s.put(D+ENABLE,7)
 def alloc(s,n):a=s.next;s.next+=n+15&~7;assert s.next<DEV+0x10000;return a
 def hook(s,u,a,n,_):
  if a==END:u.emu_stop();return
  r=[u.reg_read(g) for g in RGS];sp=u.reg_read(UC_ARM_REG_SP);arg=lambda i:s.get(sp+4*i)
  if a==symbols['reg_log_dword']:s.ret();return
  if a==symbols['op3_push_reports']:s.reports.append(u.mem_read(r[1]+1,1)[0]);s.ret(int(s.ring));return
  f=s.hooks.get(a)
  if not f:return
  if f=='IoGetDeviceInterfaces':
   assert bytes(u.mem_read(r[0],16)).hex()=='d38f5e8267645b4aabfbbb010734ff4d' and r[1:3]==[0,0]
   if f in s.fail:s.ret(0xc0000034);return
   s.next=DEV+0x100;p=s.alloc(64);u.mem_write(p,('' if 'none' in s.fail else r'\??\ACPI#QCOM24A4').encode('utf-16le')+b'\0\0');s.put(r[3],p);s.pool+=1;s.ret()
  elif f=='ExFreePool':s.pool-=1;s.ret()
  elif f=='IoGetDeviceObjectPointer':
   assert s.us(r[0])==r'\??\ACPI#QCOM24A4'
   if f in s.fail:s.ret(0xc0000022);return
   s.put(r[2],FO);s.put(r[3],DEV);s.refs+=1;s.ret()
  elif f=='ObfDereferenceObject':assert r[0]==FO;s.refs-=1;s.ret()
  elif f=='KeInitializeEvent':s.put(r[0]+4,0);s.ret()
  elif f=='IoBuildDeviceIoControlRequest':
   assert r[0]==0x228000 and r[1]==DEV and r[3]==0x30 and [arg(i)&0xff for i in range(3)]==[0,0,0]
   if f in s.fail:s.ret(0);return
   s.pkt=struct.unpack('<12I',u.mem_read(r[2],48));s.ev,s.io=arg(3),arg(4);s.sl=s.alloc(0x50);irp=s.alloc(0x70);s.put(irp+0x60,s.sl+0x28);s.ret(irp)
  elif f=='IofCallDriver':
   assert r[0]==DEV and s.get(s.sl+0x1c)==FO and s.refs==1 and s.pkt[:4]==(0x30,1,1,0) and s.pkt[4]==2 and s.pkt[5]==STRENGTH
   st=0xc0000185 if ('on' if s.pkt[11] else 'off') in s.fail else 0
   if 'off once' in s.fail and not s.pkt[11]:s.fail.discard('off once');st=0xc0000185
   if not st:
    if s.pkt[11]:assert s.on is None;s.on=s.now
    elif s.on is not None:s.now=max(s.now,s.on+80*MS);s.pulses.append((s.now-s.on)/MS);s.on=None   # op3haptics.sys waits for the 80 ms
   if s.pending:s.put(s.io,st);s.put(s.ev+4,1);s.ret(0x103)
   else:s.ret(st)
  elif f=='KeWaitForSingleObject':assert s.get(r[0]+4)==1;s.ret()
  elif f in('KeAcquireSpinLockRaiseToDpc','KeReleaseSpinLock','KeRevertToUserAffinityThreadEx','KeSetSystemAffinityThreadEx','KeGetCurrentProcessorNumberEx'):s.ret(0)
  elif f=='PsTerminateSystemThread':u.emu_stop()
  elif f in('KeDelayExecutionThread','KeWaitForMultipleObjects'):                     # one turn of the thread
   t=-struct.unpack('<q',u.mem_read(r[2] if f[2]=='D' else arg(2),8))[0];s.now+=t
   if t>1000*MS:s.sleeps+=1;assert s.on is None and not s.refs,'motor left on in standby'
   while s.script and s.script[0][0]<=s.now:s.script.pop(0)[1]()
   s.ret(0x102 if f[2]=='W' else 0)
  elif f=='KeQueryInterruptTime':u.reg_write(UC_ARM_REG_R1,s.now>>32);s.ret(s.now&0xffffffff)
  elif f=='RtlInitUnicodeString':n=len(s.utf(r[1]).encode('utf-16le'));u.mem_write(r[0],struct.pack('<HHI',n,n+2,r[1]));s.ret()
  else:raise AssertionError((f,r))
 def keys(s,m):s.u.mem_write(D+S1302,bytes([m]));s.call('op3_emit_key_mask')
 def tick(s,ms=8):s.now+=ms*MS;s.call('op3_key_pulse_tick');assert not s.pool
 def thread(s,ms,script):
  t0=s.now;w=lambda a,v:(lambda:s.put(D+a,v));s.put(D+DISP,1);s.script=[(t0+t*MS,w(a,v)) for t,a,v in script]+[(t0+ms*MS,w(STOP,1))]
  s.u.reg_write(UC_ARM_REG_R0,D);s.u.reg_write(UC_ARM_REG_SP,STACK+0xf000);s.u.reg_write(UC_ARM_REG_LR,END|1);s.u.emu_start(symbols['op3_fpc_thread']|1,0,count=5000000)
  assert not s.script and s.on is None and not s.refs and not s.pool,'thread ended with the motor on'
N=0
for pend in(False,True):
 for k in(1,2,4):                                                 # each key: one pulse per press, none for the release
  m=K(pend);m.keys(k&3) if k<4 else (m.u.mem_write(D+off('UCHAR fpc_down'),b'\x01'),m.call('op3_emit_key_mask'))
  assert m.reports==[k] and m.get(D+PULSE)==1;m.tick();assert m.on and m.refs==1
  for _ in range(9):m.tick()
  assert m.on;m.tick();assert m.on is None and m.pulses==[80] and not m.refs
  m.u.mem_write(D+off('UCHAR fpc_down'),b'\0');m.keys(0);assert not m.get(D+PULSE);[m.tick() for _ in range(20)];assert len(m.pulses)==1;N+=1
 m=K(pend);m.keys(1);m.keys(3);m.tick();m.keys(1);m.keys(3);[m.tick() for _ in range(30)];assert len(m.pulses)==1;N+=1     # second press inside a pulse
 for _ in range(5):m.keys(0);m.keys(1);[m.tick() for _ in range(15)]
 assert len(m.pulses)==6;N+=1
 m=K(pend);m.ring=False;m.keys(1);assert not m.get(D+PULSE);m.ring=True;m.keys(1);assert m.get(D+PULSE)==1;N+=1              # Windows was not told yet
 m=K(pend);m.put(D+ENABLE,0);m.keys(3);assert not m.get(D+PULSE);N+=1
 for f in('IoGetDeviceInterfaces','none','IoGetDeviceObjectPointer','on','IoBuildDeviceIoControlRequest'):                    # no vibrator: keys still work, nothing leaks
  m=K(pend);m.fail={f};m.keys(1);m.tick();[m.tick() for _ in range(20)];assert not m.refs and not m.on and not m.get(D+FILE)
  m.fail=set();m.keys(0);m.keys(2);[m.tick() for _ in range(20)];assert len(m.pulses)==1 and m.reports==[1,0,2];N+=1
 m=K(pend);m.keys(1);m.tick();m.fail={'off once'};[m.tick() for _ in range(20)];assert m.pulses==[80] and not m.refs;N+=1
 # the whole thread
 m=K(pend);m.thread(1000,[(100,PULSE,1),(500,PULSE,1)]);assert len(m.pulses)==2 and all(80<=p<=100 for p in m.pulses);N+=1
 m=K(pend);m.thread(9000,[(100,PULSE,1),(120,DISP,0),(130,PULSE,1),(8000,DISP,1)]);assert m.pulses==[80] and m.sleeps;N+=1    # display off during a pulse
 m=K(pend);m.thread(120,[(100,PULSE,1)]);assert m.pulses==[80];N+=1                                                         # driver stops during a pulse
print(f'{N} key pulse scenarios passed, SHA256 {hashlib.sha256(P.read_bytes()).hexdigest()}')
