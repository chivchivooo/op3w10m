"""Slider -> ringer profile in the built driver. Registry, WNF, SPMI and time are modelled; no device is touched."""
import struct,re,hashlib,itertools
from pathlib import Path
import pefile
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE,UC_HOOK_MEM_WRITE
from unicorn.arm_const import *
import os
SYS=Path(os.environ.get('OP3TOUCH_SYS',Path(__file__).resolve().parents[1]/'op3touch.sys')).resolve()
P=SYS
pe=pefile.PE(str(P));base=pe.OPTIONAL_HEADER.ImageBase
sym={m[1]:int(m[2],16) for m in re.finditer(r'^\s*\d+:\w+\s+(\w+)\s+(\w+)\s+op3touch.obj',SYS.with_suffix('.map').read_text(),re.M)}
lay=SYS.with_suffix('.layout').read_text()
off=lambda n:int(re.search(r'^\s*(\d+) \|\s*'+n+r'$',lay,re.M)[1])
SL,FPC,STOP,APPLIED=off('OP3_TRISTATE_SLIDER_CTX slider'),off('OP3_WORKER fpc_worker'),off('volatile ULONG stop_flag'),off('ULONG slider_applied')
D,STACK,STUB,OBS=0x400000,0x500000,0x600000,0x700000;END=STUB+0x800
G=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
# As in ShellChrome.dll 10.0.14393.953: 0x1007d6ec writes the state and publishes it, 0x100f5000 writes RingerOn.
WNF=struct.pack('<Q',0x418A063EA3BC6C75);STATE_KEY=r'Software\Microsoft\EventSounds\Sounds';STATE='RingerVibrateState';RING='RingerOn'
RAW={1:6,2:5,3:3};EXPECT={1:(0,0),2:(1,0),3:(3,1)}   # position: (RingerVibrateState, RingerOn)
ROOT=r'\Registry\Machine\Software\Microsoft'
EPS=['SpeakerPhone','Handset','WiredHeadset']
class M:
 def __init__(s):
  u=s.u=Uc(UC_ARCH_ARM,UC_MODE_THUMB);u.mem_map(base,(pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095);u.mem_write(base,bytes(pe.get_memory_mapped_image()))
  for a,n in ((D,0x10000),(STACK,0x10000),(STUB,0x1000),(OBS,0x3000)):u.mem_map(a,n)
  for i in range(3):s.put(D+SL+4*i,OBS+0x1000*i)
  u.mem_write(D+SL+0x12,b'\x01');s.put(D+FPC,42)
  s.imp={};s.raw=6;s.after=None;s.bad=False;s.no_hive=s.no_state=s.wnf_fail=False;s.missing=set()
  s.t=0;s.reg={};s.wnf=[];s.log=[];s.h={};s.nh=100;s.opens=0;s.writes=0
  for d in pe.DIRECTORY_ENTRY_IMPORT:
   for e in d.imports:a=STUB+4*len(s.imp);s.imp[a]=e.name.decode();s.put(e.address,a|1)
  u.hook_add(UC_HOOK_CODE,s.code);u.hook_add(UC_HOOK_MEM_WRITE,s.spmi,begin=OBS,end=OBS+0x2fff)
 def put(s,a,v):s.u.mem_write(a,struct.pack('<I',v))
 def get(s,a):return struct.unpack('<I',s.u.mem_read(a,4))[0]
 def w(s,a):
  b=bytes(s.u.mem_read(a,400)).decode('utf-16le','replace');return b.split('\0')[0]
 def us(s,a):n,m,p=struct.unpack('<HHI',s.u.mem_read(a,8));return bytes(s.u.mem_read(p,n)).decode('utf-16le')
 def spmi(s,u,acc,a,size,v,_):
  if a&0xfff:return
  i=(a-OBS)>>12;reg=(v>>4)&255;assert v>>27==1 and reg in(8,0x46)
  s.put(a+8,2 if s.bad else 1);s.put(a+0x18,0x80 if reg==0x46 else (s.raw>>i)&1)
 def ret(s,v=0):s.u.reg_write(G[0],v);s.u.reg_write(UC_ARM_REG_PC,s.u.reg_read(UC_ARM_REG_LR)|1)
 def code(s,u,a,n,_):
  if a==END:u.emu_stop();return
  r=[u.reg_read(g) for g in G];sp=u.reg_read(UC_ARM_REG_SP)
  if a==sym['reg_log_dword']:s.log.append((s.w(r[0]),r[1]));s.ret();return
  f=s.imp.get(a)
  if not f:return
  if f=='KeStallExecutionProcessor':s.t+=r[0]*1e-6;s.ret()
  elif f=='KeDelayExecutionThread':
   d=struct.unpack('<q',u.mem_read(r[2],8))[0];assert d==-300000 and r[:2]==[0,0];s.t+=.03
   if s.after is not None:s.raw,s.after=s.after,None
   s.ret()
  elif f=='RtlInitUnicodeString':
   L=len(s.w(r[1]))*2;u.mem_write(r[0],struct.pack('<HHI',L,L+2,r[1]));s.ret()
  elif f=='ZwOpenKey':
   s.opens+=1;ln,root,name,at,x,y=struct.unpack('<6I',u.mem_read(r[2],24));assert (ln,r[1],at,x,y)==(24,2,0x240,0,0)
   path=(s.h[root]+'\\' if root else '')+s.us(name);assert root or path==ROOT
   if s.no_hive or path.split('\\')[-1] in s.missing:s.ret(0xc0000034);return
   s.nh+=1;s.h[s.nh]=path;s.put(r[0],s.nh);s.ret()
  elif f=='ZwSetValueKey':
   assert (r[2],r[3],s.get(sp+4))==(0,4,4);s.writes+=1
   if s.no_state:s.ret(0xc000009a);return
   s.reg[s.h[r[0]],s.us(r[1])]=s.get(s.get(sp));s.ret()
  elif f=='ZwClose':del s.h[r[0]];s.ret()
  elif f=='ZwUpdateWnfStateData':
   assert bytes(u.mem_read(r[0],8))==WNF and r[2:]==[4,0] and [s.get(sp+4*i) for i in range(3)]==[0,0,0]
   if s.wnf_fail:s.ret(0xc0000034);return
   s.wnf.append(s.get(r[1]));s.ret()
  else:raise AssertionError(f)
 def tick(s,raw=None,after=None,dt=.26):
  if raw is not None:s.raw=raw
  s.after=after;s.t+=dt;u=s.u;u.reg_write(G[0],D);u.reg_write(UC_ARM_REG_SP,STACK+0xf000);u.reg_write(UC_ARM_REG_LR,END|1)
  u.emu_start(sym['op3_slider_profile_tick']|1,0,count=2000000);assert u.reg_read(UC_ARM_REG_PC)==END and not s.h,'handle leak'
 def check(s,p,eps=EPS):
  st,ring=EXPECT[p];want={(ROOT+'\\'+STATE_KEY.split('Microsoft\\')[1],STATE):st}
  want.update({(ROOT+r'\Shell\SoundsSettings'+'\\'+e,RING):ring for e in eps});assert s.reg==want,(s.reg,want);assert s.wnf[-1]==st
n=0
for p in RAW:                                                    # boot in each position: one tick is enough, once
 m=M();m.tick(RAW[p]);m.check(p);w=m.writes
 for _ in range(500):m.tick()
 assert m.writes==w and len(m.wnf)==1 and m.log.count(('SliderApplied',p))==1;n+=1
for a,b in itertools.permutations(RAW,2):                        # every move, awake and in standby
 for dt in(.26,3.):
  m=M();m.tick(RAW[a]);t=m.t;m.tick(RAW[b],dt=dt);assert m.t-t<dt+.04;m.check(b);assert len(m.wnf)==2;n+=1
 m=M();m.tick(RAW[a]);m.reg.clear();m.tick(7);m.tick(7);assert not m.reg and len(m.wnf)==1  # stuck between two contacts
 m.tick(RAW[b]);m.check(b);n+=1
 m=M();m.tick(RAW[a]);m.tick(RAW[b],after=RAW[a]);m.tick();assert len(m.wnf)==1;n+=1        # contact bounce
 m=M();m.tick(RAW[a]);m.tick(RAW[b]);m.tick(RAW[a]);m.check(a);assert len(m.wnf)==3;n+=1     # there and back
for raw in(0,1,2,4,7):                                           # codes no real position gives
 m=M();m.tick(raw);m.tick(raw);assert not m.opens;n+=1
m=M();m.tick(6);m.reg[ROOT+r'\EventSounds\Sounds',STATE]=3        # profile changed by hand in Windows
for _ in range(1000):m.tick()
assert m.reg[ROOT+r'\EventSounds\Sounds',STATE]==3 and len(m.wnf)==1;m.tick(3);m.check(3);n+=1
m=M();m.tick(6);m.bad=True;[m.tick() for _ in range(9)];m.bad=False;m.tick();assert len(m.wnf)==1;n+=1
for fault in('no_hive','no_state','wnf_fail'):                   # too early in boot, then ready
 m=M();setattr(m,fault,True);[m.tick(5) for _ in range(100)];assert not m.wnf and not any(k=='SliderApplied' for k,_ in m.log)
 setattr(m,fault,False);m.tick();m.check(2);n+=1
 m=M();setattr(m,fault,True);[m.tick(5) for _ in range(400)];o=m.opens
 assert [v>>30 for k,v in m.log if k=='SliderApplied']==[3];m.tick();assert m.opens==o     # gives up, logs once
 setattr(m,fault,False);m.tick(3);m.check(3);n+=1                                            # the next move works again
m=M();m.missing={'Handset'};m.tick(6);m.check(1,['SpeakerPhone','WiredHeadset']);n+=1
m=M();m.missing={'SoundsSettings'};m.tick(6);m.check(1,[]);n+=1
for f in(FPC,STOP):
 m=M();m.put(D+f,0 if f==FPC else 1);m.tick(6);assert not m.opens;n+=1
print(f'{n} slider profile scenarios passed, SHA256 {hashlib.sha256(P.read_bytes()).hexdigest()}')
