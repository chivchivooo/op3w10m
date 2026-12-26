# Disk link sleep: our hib_* code against a model of the UFS host controller and its clock gates.
# The model fails on any host register access without the bus clock, on any request to a sleeping link, and on
# lost requests. Races: the other CPU is stopped after every single instruction. Usage: python test_ufs_sleep.py
from emu import *
import emu
from unicorn import UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ
ok = True
def check(n, c, extra=''):
    global ok
    ok &= bool(c); print('%-86s %s %s' % (n, 'ok' if c else 'FAIL', extra if not c else ''))
hci, g75, g76, g83, g88 = [alloc(0x1010) + 0xF & ~0xF for _ in range(5)]
GU, GH = sym['g_ufs'], sym['g_hib']
F = dict(table=0, fn=4, lock=24, asleep=28, gated=32, calls=36, inside=40, looks=44, seen=48, ie=52, cfg1=56, broken=60, since=64, rec=72)
G = lambda n: r32(GH + F[n]); rec = lambda i: r32(GH + F['rec'] + 4 * i)
CLK = {g75 + 0x08: 'axi', g75 + 0x0C: 'ahb', g75 + 0x10: 'txc', g75 + 0x14: 'rxc', g75 + 0x18: 'tx0', g75 + 0x1C: 'rx0', g75 + 0x38: 'noc', g76 + 0x0C: 'uni', g76 + 0x10: 'ice', g83 + 0x14: 'agg'}
class M: pass
m = M()
def reset_model():
    m.link = 'up'; m.err = []; m.enter_ok = m.exit_ok = True; m.uics = []; m.noise = 0; m.done = 0; m.db = 0; m.started = 0; m.irqs = 0; m.resets = 0; m.isr_calls = 0; m.events = 0; m.on_wait = None
    uc.mem_write(hci, bytes(0x1000)); w32(hci, 0x0107001F); w32(hci + 8, 0x10100); w32(hci + 0x24, 0x31A85); w32(hci + 0x30, 0x10F); w32(hci + 0x34, 1); w32(hci + 0xDC, 0x04012345)
    # list addresses and run bits as Windows leaves them (0x70 is from the UfsWk records of this phone)
    w32(hci + 0x50, 0xFF750000); w32(hci + 0x60, 1); w32(hci + 0x70, 0xFF74D000); w32(hci + 0x80, 1)
    for a, v in {g75 + 0x08: 0x4221, g75 + 0x0C: 0x20008001, g75 + 0x10: 1, g75 + 0x14: 1, g75 + 0x18: 0x4001, g75 + 0x1C: 0x4001, g75 + 0x38: 1, g76 + 0xC: 0x14221, g76 + 0x10: 0x4221, g83 + 0x14: 1}.items(): w32(a, v)
    uc.mem_write(GH, bytes(F['rec'] + 96)); w32(g75 + 4, 0xA0222000)
running = lambda n: not r32([a for a, k in CLK.items() if k == n][0]) >> 31
bad = lambda t: m.err.append(t + ' pc %x' % (uc.reg_read(UC_ARM_REG_PC) - OP3_B + 0x10000))
def on_rd(u, t, a, size, val, _):
    if hci <= a < hci + 0x1000 and not running('ahb'): bad('read of host reg %x without clock' % (a - hci))
def on_wr(u, t, a, size, val, _):
    if a in CLK:
        n = CLK[a]
        if val & 1: val &= 0x7FFFFFFF
        else:
            if m.link != 'hib': bad('clock %s off with link %s' % (n, m.link))
            val |= 0x80000000
        m.fix = (a, val & 0xFFFFFFFF)
    elif hci <= a < hci + 0x1000:
        o = a - hci
        if not running('ahb'): bad('write of host reg %x without clock' % o)
        if o == 0x20: m.fix = (a, r32(a) & ~val)
        if o == 0xDC and not val & 1 << 26 and m.link != 'hib': bad('disk clock off with link ' + m.link)
        if o == 0x90:
            m.uics.append(val); need = [n for n in ('axi', 'uni', 'ice', 'txc', 'rxc') if not running(n)]
            if need: bad('uic without clocks %s' % need)
            if r32(hci + 0x24): bad('uic with interrupts on')
            if not r32(hci + 0xDC) >> 26 & 1: bad('uic without the disk clock')
            is_ = 0x400
            if val == 0x17:
                if m.link != 'up' or m.db: bad('enter with link %s doorbell %x' % (m.link, m.db))
                if m.enter_ok: m.link = 'hib'; is_ |= 0x40 | m.noise
            elif val == 0x18:
                if m.link != 'hib': bad('exit with link ' + m.link)
                if m.exit_ok: m.link = 'up'; is_ |= 0x20 | m.noise
                else: m.link = 'dead'
            else: bad('uic %x' % val)
            m.fix = (hci + 0x20, r32(hci + 0x20) | is_)
m.fix = None
for a in (hci, g75, g76, g83):
    uc.hook_add(UC_HOOK_MEM_WRITE, on_wr, None, a, a + 0xFFF); uc.hook_add(UC_HOOK_MEM_READ, on_rd, None, a, a + 0xFFF)
# the original miniport entries
ORIG = {n: STUB + 0x8000 + 0x4000 - d for n, d in (('io', 0), ('reset', 0x102C), ('adapter', 0xE04), ('unit', 0xD2C), ('isr', 0xFD4))}
def orig(n):
    a = [uc.reg_read(x) for x in R]
    def f():
        if n != 'isr' and m.link not in ('up', 'dead'): bad(n + ' reached the miniport with link ' + m.link)
        if not running('ahb'): bad(n + ' reached the miniport without clock')
        if n == 'isr' and r32(hci + 0x24) == 0 and m.link == 'hib': bad('isr while asleep')
        if n == 'io': m.started += 1
        if n == 'reset': m.resets += 1; m.link = 'up'
        if n == 'isr': m.isr_calls += 1
        m.args = [uc.reg_read(x) for x in R[:3]]; ret(0x55)
    return f
for n, a in ORIG.items(): uc.mem_write(a, b'\x70\x47'); hooks[a] = orig(n)
SLOT = {'io': 0xC, 'reset': 0x18, 'adapter': 0x4C, 'unit': 0x7C, 'isr': 0x10}
table = alloc(0x80); ext = alloc(0x200); fdo = alloc(0x100); fobj = alloc(16)
w32(fobj + 4, fdo); w32(ext + 4, fdo); w32(ext + 0x188, table)
devext_off = 0x28; w32(fdo + devext_off, ext)
def fresh():
    reset_model(); uc.mem_write(table, bytes(0x80)); w32(table, 0x80, 0x11)
    for n in SLOT: w32(table + SLOT[n], ORIG[n] | 1)
    uc.mem_write(GU, bytes(100)); w32(GU + 60, fobj); w32(GU + 68, fdo); w32(GU + 72, g75, g76, g83, g88, hci)   # worker is 8 bytes since v2
irql = [0]; B = {'wait': False}
class Blocked(Exception): pass
def on_import(name):
    a = [uc.reg_read(x) for x in R]
    if name == 'KeGetCurrentIrql': return ret(irql[0])
    if name == 'KeInitializeSpinLock': w32(a[0], 0); return ret()
    if name == 'KeAcquireSpinLockRaiseToDpc':
        assert irql[0] < 2, 'raise at dispatch'
        if r32(a[0]): m.blocked = True; uc.emu_stop(); return
        w32(a[0], 1); o = irql[0]; irql[0] = 2; return ret(o)
    if name == 'KeReleaseSpinLock': assert r32(a[0]) == 1; w32(a[0], 0); irql[0] = a[1]; return ret()
    if name == 'KeStallExecutionProcessor': kernel['t'] += 10 * a[0]; return ret()
    if name == 'KeSetEvent': m.events += 1; assert irql[0] <= 2; return ret()
    if name == 'KeWaitForSingleObject':
        if m.on_wait: m.on_wait()
        return ret(0x102)
    if name == 'IoBuildDeviceIoControlRequest': m.io = (a[0], a[1]); return ret(0x81234560)
    if name == 'IofCallDriver': assert m.io[0] == 0x2D5000; m.link = 'up'; m.resets += 1; return ret(0)
    if name == 'KeInitializeEvent': return ret()
    return base(name)
base = emu.on_import; emu.on_import = on_import
step = {'n': 0, 'at': None}
def fixer(u, addr, size, _):
    if step['at'] is not None and step['n'] >= step['at']: u.emu_stop(); return
    step['n'] += 1
    if m.fix: w32(*m.fix); m.fix = None
uc.hook_add(UC_HOOK_CODE, fixer)
regvals.clear()
HOOKED = lambda n: r32(table + SLOT[n])
# ---- start: hook, self test ----
fresh(); call(sym['hib_start'], alloc(16))
check('hooks in, five test sleeps, nothing broken', rec(1) == 1 and rec(17) == 5 and rec(2) == 5 and rec(3) == 5 and not G('broken') and m.link == 'up' and all(HOOKED(n) != ORIG[n] | 1 for n in SLOT), [rec(i) for i in range(20)])
check('no rule broken, record written', not m.err and len(regvals.get('UfsHib', b'')) == 96, m.err[:3])
check('clocks, disk clock and interrupts exactly as before', [r32(a) for a in CLK] == [0x4221, 0x20008001, 1, 1, 0x4001, 0x4001, 1, 0x14221, 0x4221, 1] and r32(hci + 0xDC) == 0x04012345 and r32(hci + 0x24) == 0x31A85 and r32(hci + 0x20) == 0)
print('   enter %d us, exit %d us in the model' % (rec(5), rec(6)))
def asleep():
    for _ in range(8):
        call(sym['hib_try'])
        if G('asleep'): return True
    return False
# ---- requests ----
irql[0] = 0
for n in ('io', 'reset', 'adapter', 'unit'):
    for lvl in (0, 2, 5):
        assert asleep(), n; assert m.link == 'hib'; irql[0] = lvl; r = call(HOOKED(n) & ~1, 0x111, 0x222, 0x333)
        assert irql[0] == lvl; irql[0] = 0
        check('%-7s at IRQL %d wakes the link first, arguments and result pass' % (n, lvl), r & 0xFF == 0x55 and m.args == [0x111, 0x222, 0x333] and m.link == 'up' and not G('asleep') and not G('gated') and not G('inside') and not G('lock') and not m.err, m.err[:3])
assert asleep(); c = m.isr_calls; r = call(HOOKED('isr') & ~1, 0x111)
check('interrupt while asleep: not ours, no register touched', r & 0xFF == 0 and m.isr_calls == c and not m.err and m.link == 'hib'); call(sym['hib_wake'])
r = call(HOOKED('isr') & ~1, 0x111); check('interrupt while awake reaches the miniport', r & 0xFF == 0x55 and m.isr_calls == c + 1)
# ---- busy ----
for what, a, v in (('request in the doorbell', 0x58, 4), ('task request', 0x78, 1), ('interrupt pending', 0x20, 1), ('controller off', 0x34, 0), ('no device', 0x30, 0x10E), ('interrupts off', 0x24, 0)):
    o = r32(hci + a); w32(hci + a, v); u = len(m.uics); check('stays awake: ' + what, not asleep() and len(m.uics) == u); w32(hci + a, o)
n = 0
for _ in range(30):
    call(sym['hib_try']); call(sym['hib_try']); n += G('asleep'); call(HOOKED('io') & ~1, 1, 2, 3)
check('stays awake while requests keep coming', n == 0 and not m.err)
# ---- failures ----
fresh(); call(sym['hib_start'], alloc(16)); m.enter_ok = False
for _ in range(9): call(sym['hib_try'])
check('enter refused: awake, interrupts back, marked broken', rec(8) == 2 and G('broken') == 1 and not G('asleep') and r32(hci + 0x24) == 0x31A85 and not m.err and running('axi'), m.err)
fresh(); call(sym['hib_start'], alloc(16)); assert asleep(); m.exit_ok = False; call(HOOKED('io') & ~1, 1, 2, 3)
check('exit failed: clocks on, interrupts back, request passed on, broken', rec(8) == 3 and G('broken') == 1 and all(running(n) for n in CLK.values()) and r32(hci + 0x24) == 0x31A85 and not m.err, m.err)
u = len(m.uics); [call(sym['hib_try']) for _ in range(9)]; check('and no further sleep', len(m.uics) == u)
fresh(); m.enter_ok = False; call(sym['hib_start'], alloc(16)); check('failure in the self test: one bus reset at once', G('broken') == 2 and m.resets == 1 and rec(8) == 2, (G('broken'), m.resets, rec(8)))
fresh(); m.noise = 4; call(sym['hib_start'], alloc(16)); check('link noise from the sleep is cleared before interrupts return', rec(17) == 5 and not r32(hci + 0x20) and rec(16) & 4 and not G('broken'))
# ---- wrong build ----
for what, f in (('other miniport build', lambda: w32(table + 0x7C, ORIG['unit'] + 5)), ('table size', lambda: w32(table, 0x7C)), ('wild pointer', lambda: w32(ext + 0x188, 0x12345678)), ('auto-hibernate controller', lambda: w32(hci, 0x0187001F))):
    fresh(); f(); before = bytes(uc.mem_read(table, 0x80)); call(sym['hib_start'], alloc(16)); w32(ext + 0x188, table)
    check('refused, table untouched: ' + what, not rec(1) and rec(8) >> 4 == 0xE and bytes(uc.mem_read(table, 0x80)) == before and not m.uics)
# ---- device stop and restart (v4) ----
gone = [False]
def after_stop(u, t, a, size, val, _):
    if gone[0]: bad('register touched after the stop')
for x in (hci, g75, g76, g83): uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, after_stop, None, x, x + 0xFFF)
def stopped():                                          # what op3_ufs_wake_stop does next: unmap and forget
    gone[0] = True; uc.mem_write(GU, bytes(100))
def passes():
    e = m.events
    for n in SLOT:
        for lvl in (0, 2, 5):
            irql[0] = lvl; r = call(HOOKED(n) & ~1, 0x111, 0x222, 0x333)
            if r & 0xFF != 0x55 or irql[0] != lvl: return False
    irql[0] = 0; return m.events == e
isr_model, m.link = m.link, 'up'
_running = running
for state in ('awake', 'asleep'):
    fresh(); call(sym['hib_start'], alloc(16)); hooked = bytes(uc.mem_read(table, 0x80))
    if state == 'asleep': assert asleep()
    call(sym['hib_stop'])
    check('stop while %s: link up, hooks left in place' % state, m.link == 'up' and not G('asleep') and not G('gated') and not G('lock') and bytes(uc.mem_read(table, 0x80)) == hooked and not m.err, m.err[:3])
    keep = bytes(uc.mem_read(GU, 100)); stopped()
    running = lambda n: True
    # the model's own miniport stub reads registers: only our code counts here
    o_orig = {a: hooks[a] for a in ORIG.values()}
    for a in ORIG.values(): hooks[a] = lambda: ret(0x55)
    check('   after it every call passes, no register, no event, any IRQL', passes() and not m.err, m.err[:3])
    hooks.update(o_orig); running = _running; gone[0] = False; uc.mem_write(GU, keep)
    call(sym['hib_start'], alloc(16))
    check('   restart: same hooks, sleeps again, originals not overwritten', rec(1) == 1 and rec(17) == 5 and bytes(uc.mem_read(table, 0x80)) == hooked and [r32(GH + F['fn'] + 4 * i) for i in range(5)] == [ORIG[n] | 1 for n in ('io', 'reset', 'adapter', 'unit', 'isr')] and not m.err, (rec(1), rec(17), rec(8), m.err[:3]))
    call(HOOKED('io') & ~1, 1, 2, 3); check('   and requests still reach the miniport once', m.args == [1, 2, 3] and not m.err)
call(sym['hib_stop']); w32(table + SLOT['unit'], 0x1235); call(sym['hib_start'], alloc(16))
check('restart with a foreign slot: refused, no sleep', not rec(1) and rec(8) == 0xE5 and not asleep())
fresh(); call(sym['hib_stop']); check('stop before the hooks were ever set', not m.uics and not m.err)
# ---- races, both ways, at every instruction ----
STACK_B = 0x81E00000
part = int(sys.argv[1]) if len(sys.argv) > 1 else None
lane, lanes = (int(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) > 3 else (0, 1)
def run(ctx, stop_after=None):
    uc.context_restore(ctx['c']); irql[0] = ctx['irql']; m.blocked = False; step['n'], step['at'] = 0, stop_after
    uc.emu_start(uc.reg_read(UC_ARM_REG_PC) | 1, END, timeout=30 * 1000000)
    step['at'] = None
    if m.fix: w32(*m.fix); m.fix = None
    ctx['c'] = uc.context_save(); ctx['irql'] = irql[0]
    ctx['done'] = uc.reg_read(UC_ARM_REG_PC) == END; ctx['blocked'] = m.blocked
    if ctx['done'] and ctx.get('stop'): gone[0] = True          # the registers are unmapped from here on
    return ctx['done']
def thread(va, sp, lvl, *args):
    uc.reg_write(UC_ARM_REG_SP, sp); uc.reg_write(UC_ARM_REG_LR, END | 1); uc.reg_write(UC_ARM_REG_PC, va & ~1); uc.reg_write(UC_ARM_REG_CPSR, uc.reg_read(UC_ARM_REG_CPSR) | 0x20)
    for x, v in zip(R, args): uc.reg_write(x, v)
    uc.reg_write(UC_ARM_REG_PC, va | 1)
    return {'c': uc.context_save(), 'irql': lvl, 'done': False, 'blocked': False}
def race(first, second, n):
    a, b = first(), second(); run(a, n)
    if a['done']: run(b); return None
    for _ in range(20):
        if not b['done']: run(b)
        if not a['done']: run(a)
        if a['done'] and b['done']: return True
    return False
S = lambda: dict(thread(sym['hib_stop'], STACK - 0x100, 0), stop=True)
T = lambda: thread(sym['hib_try'], STACK - 0x100, 0); I = lambda: thread(HOOKED('io'), STACK_B, 0, 1, 2, 3); W = lambda: thread(sym['hib_wake'], STACK - 0x100, 0); I2 = lambda: thread(HOOKED('io'), STACK_B - 0x40000, 0, 1, 2, 3)
fresh(); call(sym['hib_start'], alloc(16)); base_io = m.started
def one(first, second, n, prep):
    gone[0] = False; w32(GH + F['rec'] + 4, 1)
    irql[0] = 0; call(sym['hib_wake']); w32(GH + F['looks'], 0); w32(GH + F['seen'], G('calls'))
    if prep == 'ready': call(sym['hib_try']); call(sym['hib_try']); assert not G('asleep')
    else: assert asleep()
    s = m.started; u0 = len(m.uics); r = race(first, second, n); one.uics.add(tuple(m.uics[u0:]))
    good = r is not False and not m.err and m.started == s + (2 if second is I2 else 1) and not G('lock') and not G('inside') and (G('asleep') == 0) == (m.link == 'up') and (r32(hci + 0x24) == 0x31A85) == (m.link == 'up')
    return r, good
part_done = 0
for name, first, second, prep in (('request during the going to sleep', T, I, 'ready'), ('going to sleep during a request', I, T, 'ready'), ('two requests wake the link together', I, I2, 'asleep'), ('request during a wake by the thread', W, I, 'asleep'), ('wake by the thread during a request', I, W, 'asleep'), ('request during the stop, link asleep', S, I, 'asleep'), ('stop during a request, link asleep', I, S, 'asleep'), ('stop during a request, link up', I, S, 'ready'))[slice(None) if part is None else slice(part, part + 1)]:
    n = lane; k = 0; allgood = True; one.uics = set()
    fresh(); call(sym['hib_start'], alloc(16))
    while True:
        r, good = one(first, second, n, prep); allgood &= good
        if not good: print('   at instruction', n, m.err[:3], G('asleep'), m.link, r); break
        n += lanes; k += 1
        if r is None: break
    print('   link commands seen:', sorted(one.uics)); check('race: %s, %d stop points' % (name, k), allgood and n > (40 if first is I and prep == 'ready' else 30 if first is S else 150))
print('ALL OK' if ok else 'FAILED'); sys.exit(not ok)
