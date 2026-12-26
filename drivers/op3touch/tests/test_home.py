"""Home button in the built driver. The sensor is modelled: its line goes high when a finger touches it while it is
armed, and stays high until the driver sends the "arm" command, also if the finger is long gone."""
from test_key_pulse import K,off,D,MS,DISP,STOP,STACK,END,symbols
from kernel_model import *
F={n:off(t) for n,t in dict(irq='const volatile ULONG \\* fpc_irq',state='ULONG fpc_state',bio='volatile ULONG fpc_bio_active',cool='volatile ULONGLONG fpc_bio_cooldown_until',
 pending='volatile ULONG fpc_home_pending',ready='BOOLEAN fpc_irq_ready',lit='ULONGLONG disp_on_at').items()}
LINE=0x4F0000;ARM=0x0C
class H(K):
 def __init__(s):
  super().__init__();s.u.mem_map(LINE,0x1000);s.put(D+F['irq'],LINE);s.put(D+F['state'],1);s.finger=s.line=False;s.armed=True;s.home=[];s.arms=[];s.refuse=False;s.now=500_000_000
 def level(s):
  if s.armed and s.finger:s.line=True;s.armed=False
  s.put(LINE+4,int(s.line))
 def hook(s,u,a,n,x):
  if a==symbols['op3_fpc_send']:
   r=[u.reg_read(g) for g in RGS];assert r[1]==ARM and not s.get(D+F['bio']),'sensor used while Windows Hello has it'
   rc=next(x for x in r[2:] if STACK<x<STACK+0x10000)   # the compiler drops the constant argument
   s.arms.append(s.now);s.put(rc,5 if s.refuse else 0)
   if not s.refuse:s.arm()
   s.ret(0);return
  super().hook(u,a,n,x)
  if s.hooks.get(a) in('KeDelayExecutionThread','KeWaitForMultipleObjects'):
   s.level();k=s.get(D+F['pending'])
   if k:s.home+=[round((s.now-s.t0)/MS)]*k;s.put(D+F['pending'],0)
 def arm(s):s.line=False;s.armed=True;s.level()
 def lit(s,_=0):s.u.mem_write(D+F['lit'],struct.pack('<Q',s.now))                # the display has just come on
 def touch(s,v):s.finger=v;s.level()
 def hello(s,v):                                                  # what op3_fpc_bio_callback stores
  s.put(D+F['bio'],int(v));s.u.mem_write(D+F['ready'],b'\0')
  if v:s.put(D+F['pending'],0);s.armed=s.line=False;s.level()
  else:s.arm();s.u.mem_write(D+F['cool'],struct.pack('<Q',s.now+1500*MS))
 def run(s,ms,*script):
  s.t0=t0=s.now;s.put(D+DISP,1);s.put(D+STOP,0);s.home=[];s.arms=[]
  s.script=[(t0+t*MS,(lambda f=f,v=v:f(v))) for t,f,v in script]+[(t0+ms*MS,lambda:s.put(D+STOP,1))]
  s.u.reg_write(UC_ARM_REG_R0,D);s.u.reg_write(UC_ARM_REG_SP,STACK+0xf000);s.u.reg_write(UC_ARM_REG_LR,END|1);s.u.emu_start(symbols['op3_fpc_thread']|1,0,count=50000000)
  assert not s.script;return len(s.home)
def presses(m,*at,length=100):return [x for t in at for x in((t,m.touch,True),(t+length,m.touch,False))]
def check(what,ok):
 print(('ok   ' if ok else 'FAIL ')+what);return ok
r=[];m=H();r.append(check('three presses, three times Home',m.run(4000,*presses(m,500,1500,2500))==3 and len(m.arms)<=6))
r.append(check('Windows knows within 30 ms: %s'%[a-b for a,b in zip(m.home,(500,1500,2500))],all(0<=a-b<=30 for a,b in zip(m.home,(500,1500,2500)))))
m=H();r.append(check('five quick presses, 300 ms apart',m.run(4000,*presses(m,500,800,1100,1400,1700))==5))
m=H();r.append(check('presses of 30 to 700 ms',m.run(9000,*[x for i,l in enumerate((30,60,100,140,160,200,300,700)) for x in presses(m,500+1000*i,length=l)])==8))
m=H();r.append(check('held for 2 s: Home once, and works after it',m.run(6000,*presses(m,500,length=2000),*presses(m,4000,5000))==3))
m=H();r.append(check('unlocked by finger, finger stays 3 s: no Home from it, works after it',m.run(9000,(50,m.lit,0),(200,m.touch,True),(300,m.hello,True),(900,m.hello,False),(3900,m.touch,False),*presses(m,6000,7000))==2 and min(m.home)>6000))
m=H();r.append(check('touched just after Windows Hello: works after it',m.run(8000,(300,m.hello,True),(900,m.hello,False),*presses(m,1200),*presses(m,4000,5000))==2))
m=H();r.append(check('Home right after the display came on: later, but not lost',m.run(5000,(100,m.lit,0),*presses(m,500),*presses(m,3000))==2 and 800<=m.home[0]<=850 and m.home[1]<=3030))
m=H();r.append(check('sensor left alone while Windows Hello has it',m.run(6000,(300,m.hello,True),(400,m.touch,True),(5000,m.touch,False),(5500,m.hello,False))==0))
m=H();m.refuse=True;m.touch(True);k=m.run(3000);m.refuse=False;m.touch(False);r.append(check('sensor refuses for a while: not given up',k==0 and m.run(5000,*presses(m,2500))==1))
m=H();r.append(check('finger resting for 10 s: at most two commands a second',m.run(12000,*presses(m,500,length=10000))==1 and len(m.arms)<=23))
m=H();r.append(check('nothing sent without need',m.run(5000)==0 and not m.arms))
raise SystemExit(0 if all(r) else 1)
