#!/usr/bin/env python3
"""Runs the built op3haptics.sys in an ARM emulator against a model of the kernel, of the power bus and of the
motor block. Needs: pip install unicorn pefile. Usage: python3 test_op3haptics.py op3haptics.sys"""
import struct, sys
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import *

SYS = sys.argv[1] if len(sys.argv) > 1 else 'op3haptics.sys'
R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
STUB, HEAP, STACK, END = 0x20000000, 0x30000000, 0x40000000, 0x20008000
OK, PENDING, SET, GET = 0, 0x103, 0x228000, 0x22C004
MS = 10000
SETUP = {0x4C: 1, 0x4D: 1, 0x4E: 0, 0x4F: 0, 0x50: 1, 0x52: 1, 0x53: 1, 0x54: 0x1C, 0x55: 4, 0x56: 1, 0x58: 1, 0x5C: 0xF, 0x48: 1}


class Phone:
    def __init__(self, pending=False, base=0x82400000):
        pe = pefile.PE(SYS)
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        delta = base - pe.OPTIONAL_HEADER.ImageBase
        img = bytearray(pe.get_memory_mapped_image())
        img += bytes(pe.OPTIONAL_HEADER.SizeOfImage - len(img))
        for block in getattr(pe, 'DIRECTORY_ENTRY_BASERELOC', []):
            for e in block.entries:
                if e.type == 3:
                    struct.pack_into('<I', img, e.rva, struct.unpack_from('<I', img, e.rva)[0] + delta & 0xFFFFFFFF)
                elif e.type == 7:                         # MOVW + MOVT
                    h = list(struct.unpack_from('<4H', img, e.rva))
                    get = lambda a, b: (a & 15) << 12 | (a & 0x400) << 1 | (b & 0x7000) >> 4 | b & 255
                    v = (get(*h[:2]) | get(*h[2:]) << 16) + delta & 0xFFFFFFFF
                    for i, x in ((0, v & 0xFFFF), (2, v >> 16)):
                        h[i] = h[i] & ~0x40F | x >> 12 | (x & 0x800) >> 1
                        h[i + 1] = h[i + 1] & ~0x70FF | (x & 0x700) << 4 | x & 255
                    struct.pack_into('<4H', img, e.rva, *h)
                else:
                    assert e.type == 0
        uc.mem_map(base, len(img) + 4095 & ~4095); uc.mem_write(base, bytes(img))
        for a in (STUB, HEAP, STACK): uc.mem_map(a, 0x10000)
        self.names, self.next = {}, HEAP + 0x100
        uc.mem_write(STUB + 0x60, b'\x70\x47')
        for d in pe.DIRECTORY_ENTRY_IMPORT:
            for i in d.imports:
                a = STUB + 0x100 + 4 * len(self.names)
                self.names[a] = i.name.decode(); uc.mem_write(a, b'\x70\x47')
                self.w(i.address + delta, a | 1)
                if i.name == b'IoFileObjectType': self.w(i.address + delta, self.alloc(struct.pack('<I', 0xF11E)))
        uc.hook_add(UC_HOOK_CODE, self.hook, begin=STUB, end=STUB + 0xFFFF)
        self.pending, self.now = pending, 50_000_000
        # device power: 1 = D0, 4 = D3. Requests run at once, or (late) only when somebody waits or later.
        self.late, self.d, self.system, self.queue, self.back, self.power, self.owned = pending, 1, 1, [], [], [], {}
        self.lock_busy = self.guarded = False; self.hang = 0; self.cancelled = 0; self.lost = False
        self.reg = {4: 0x15, 5: 9, 0x0A: 0}; self.ops = []; self.fail = {}; self.turning = []; self.brake = 2
        self.locked = self.critical = False; self.waits = []; self.open = set(); self.iface = None; self.attached = self.deleted = False
        self.done = []; self.lower_status = OK; self.refuse = set(); self.lower_calls = 0
        self.drv, self.pdo = self.alloc(bytes(0xA8)), self.alloc(bytes(0xB8)); self.w(self.drv + 0x18, self.alloc(bytes(8)))
        self.w(self.pdo + 0x1C, 0x2000)
        self.bus = self.alloc(bytes(0xB8))
        assert self.call(base + pe.OPTIONAL_HEADER.AddressOfEntryPoint, self.drv, 0) == OK

    # memory and calls
    def w(self, a, *v): self.uc.mem_write(a, struct.pack('<%dI' % len(v), *v))
    def r(self, a): return struct.unpack('<I', self.uc.mem_read(a, 4))[0]
    def alloc(self, data):
        a = self.next; self.next = a + len(data) + 15 & ~7; assert self.next < HEAP + 0x10000
        self.uc.mem_write(a, data); return a
    def call(self, pc, *args):
        uc = self.uc; uc.reg_write(UC_ARM_REG_SP, STACK + 0xF000); uc.reg_write(UC_ARM_REG_LR, END | 1)
        for x, v in zip(R, args): uc.reg_write(x, v)
        uc.emu_start(pc | 1, END, count=2_000_000)
        assert uc.reg_read(UC_ARM_REG_PC) == END and uc.reg_read(UC_ARM_REG_SP) == STACK + 0xF000
        assert not self.locked and not self.critical and not self.guarded and not self.back, 'lock left behind'
        ret = uc.reg_read(R[0])
        while self.queue:                                 # late power requests, on another thread
            keep, req = self.next, self.queue.pop(0); irp = self.power_irp(1, req[0])
            self.call(self.r(self.drv + 0x38 + 4 * 0x16), self.fdo, irp); self.arrive(req[0])
            self.call(req[1] & ~1, self.fdo, 2, req[0], req[2]); self.next = max(keep, self.next)
        return ret
    # A driver routine called from inside a kernel function. then(result) gives the result of that function.
    def enter(self, pc, args, then, fifth=0):
        uc = self.uc; self.back.append((uc.context_save(), then)); sp = uc.reg_read(UC_ARM_REG_SP) - 0x100 & ~7
        self.w(sp, fifth); uc.reg_write(UC_ARM_REG_SP, sp); uc.reg_write(UC_ARM_REG_LR, STUB + 0x41)
        for x, v in zip(R, args): uc.reg_write(x, v)
        uc.reg_write(UC_ARM_REG_PC, pc | 1)
    def leave(self):
        uc = self.uc; ret = uc.reg_read(R[0]); ctx, then = self.back.pop(); uc.context_restore(ctx); v = then(ret)
        if v is not None: uc.reg_write(R[0], v); uc.reg_write(UC_ARM_REG_PC, STUB + 0x61)
    def power_irp(self, kind, state):
        sl = self.alloc(bytes(0x78)) + 0x28; irp = self.alloc(bytes(0x70)); self.uc.mem_write(sl, bytes([0x16, 2]))
        self.w(sl + 8, 0, kind, state, 0); self.w(sl + 0x18, self.fdo); self.w(irp + 0x60, sl); self.owned[irp] = sl; return irp
    def arrive(self, state):
        self.d = state; self.power.append(state)
        if state == 4 and self.lost: self.reg.update({k: 0 for k in SETUP})
    def request(self, req, v):                            # dispatch the device request, then its callback, then return v
        irp = self.power_irp(1, req[0])
        def done(_): self.arrive(req[0]); self.enter(req[1], (self.fdo, 2, req[0], req[2]), lambda _: v)
        self.enter(self.r(self.drv + 0x38 + 4 * 0x16), (self.fdo, irp), done)

    # motor block
    def bus_op(self, code, buf, out, fo):
        assert self.open == {'handle', 'file'} and fo == 0xF0F0 and self.locked
        assert self.d == 1 and self.system == 1, 'register access without power'
        _, reg, n = struct.unpack('<3I', self.uc.mem_read(buf, 12)); assert n == 1
        k = len(self.ops); write = code == 0x85B52410
        v = self.uc.mem_read(buf + 12, 1)[0] if write else self.reg.get(reg, 0)
        if reg == 0x0A and self.brake_left: v |= 2; self.brake_left -= 1
        self.ops.append(('W' if write else 'R', reg, v))
        if self.fail.get(k) or self.fail.get(('W' if write else 'R', reg)): return 0xC0000185
        if not write: self.uc.mem_write(out, bytes([v])); return OK
        was = self.running(); self.reg[reg] = v
        if reg == 0x59 and v == 1: self.reg[0x0A] &= ~8
        if self.running() and not was: self.turning.append([self.now, None, self.reg[0x51]])
        if was and not self.running(): self.turning[-1][1] = self.now; self.brake_left = self.brake
        return OK
    brake_left = 0
    def running(self): return self.reg.get(0x70) == 0x80 and self.reg.get(0x46) == 0x80 and not self.reg[0x0A] & 8

    def hook(self, uc, a, n, _):
        name = self.names.get(a)
        if a == STUB + 0x40: self.leave(); return
        if not name: return
        r = [uc.reg_read(x) for x in R]; sp = uc.reg_read(UC_ARM_REG_SP); arg = lambda i: self.r(sp + 4 * i); ret = 0
        if name == 'IoCreateDevice':
            assert r[1] % 4 == 0; self.fdo = self.alloc(bytes(0xB8)); self.ext = self.alloc(b'\xCC' * r[1])
            self.w(self.fdo + 0x28, self.ext); self.w(self.fdo + 0x1C, 0x80); self.w(arg(2), self.fdo)
        elif name == 'IoRegisterDeviceInterface':
            assert bytes(uc.mem_read(r[1], 16)).hex() == 'd38f5e8267645b4aabfbbb010734ff4d' and r[0] == self.pdo; self.w(r[3], 0x00040002, 0x1234)
        elif name == 'IoAttachDeviceToDeviceStack': self.attached = name not in self.refuse; ret = self.pdo if self.attached else 0
        elif name == 'IoSetDeviceInterfaceState': self.iface = r[1]; assert not self.locked; ret = 0xC0000034 if name in self.refuse else 0
        elif name == 'IoDetachDevice': self.attached = False
        elif name == 'IoDeleteDevice': assert not self.attached and not self.open; self.deleted = True
        elif name == 'KeInitializeEvent': self.w(r[0], r[1], r[2] & 255)
        elif name == 'KeEnterCriticalRegion': assert not self.critical; self.critical = True
        elif name == 'KeLeaveCriticalRegion': assert self.critical and not self.locked; self.critical = False
        elif name == 'KeSetEvent':
            if r[0] == self.lock_at(): assert self.locked and not self.lock_busy; self.locked = False
            self.w(r[0] + 4, 1)
        elif name == 'KeWaitForSingleObject':
            limit = -struct.unpack('<q', uc.mem_read(arg(0), 8))[0] if arg(0) else 0; assert 0 <= limit <= 3000 * MS
            if r[0] == self.lock_at() and self.lock_busy:
                assert limit, 'would wait for ever'; self.now += limit; uc.reg_write(R[0], 0x102); return
            if r[0] == self.power_at() and self.queue: self.request(self.queue.pop(0), 0); return
            if limit and not self.r(r[0] + 4): self.now += limit; uc.reg_write(R[0], 0x102); return
            assert self.r(r[0] + 4) == 1, 'would wait for ever'
            if r[0] == self.lock_at(): assert self.critical and not self.locked; self.locked = True; self.w(r[0] + 4, 0)
        elif name == 'KeDelayExecutionThread':
            t = struct.unpack('<q', uc.mem_read(r[2], 8))[0]; assert -200 * MS < t < 0; self.now -= t; self.waits.append(-t)
        elif name == 'KeQueryInterruptTime': uc.reg_write(R[1], self.now >> 32); ret = self.now & 0xFFFFFFFF
        elif name == 'ZwOpenFile':
            _, root, us, attr, _, _ = struct.unpack('<6I', uc.mem_read(r[2], 24)); ln, _, p = struct.unpack('<HHI', uc.mem_read(us, 8))
            self.path = bytes(uc.mem_read(p, ln)).decode('utf-16le'); assert attr == 0x240 and not root
            if name in self.refuse: ret = 0xC0000034
            else: self.w(r[0], 0x77); self.open.add('handle')
        elif name == 'ObReferenceObjectByHandle':
            assert r[0] == 0x77 and r[2] == 0xF11E
            if name in self.refuse: ret = 0xC0000024
            else: self.w(arg(0), 0xF0F0); self.open.add('file')
        elif name == 'IoGetRelatedDeviceObject': assert r[0] == 0xF0F0; ret = self.bus
        elif name == 'ObfDereferenceObject': assert r[0] == 0xF0F0; self.open.remove('file')
        elif name == 'ZwClose': assert r[0] == 0x77; self.open.remove('handle')
        elif name == 'IoBuildDeviceIoControlRequest':
            assert (r[0], r[3], arg(1)) in ((0x85B5240C, 12, 1), (0x85B52410, 16, 0)) and r[1] == self.bus
            sl = self.alloc(bytes(0x50)); self.irp = self.alloc(bytes(0x70)); self.w(self.irp + 0x60, sl + 0x28)
            self.req = (r[0], r[2], arg(0), arg(3), arg(4), sl); ret = 0 if name in self.refuse else self.irp
        elif name == 'IofCallDriver' and r[0] == self.bus:
            code, buf, out, ev, io, sl = self.req; self.next = self.irp - 0x60 if False else self.next
            if self.hang: self.hang -= 1; self.hung = (io, ev); uc.reg_write(R[0], PENDING); assert self.d == 1 and self.locked; return
            st = self.bus_op(code, buf, out, self.r(sl + 0x1C)); ret = st
            if self.pending: self.w(io, st, 1); self.w(ev + 4, 1); ret = PENDING
        elif name == 'IoCancelIrp': assert self.guarded and r[0] == self.irp; self.cancelled += 1; self.w(self.hung[0], 0xC0000120, 0); self.w(self.hung[1] + 4, 1); ret = 1
        elif name == 'KeEnterGuardedRegion': assert not self.guarded; self.guarded = True
        elif name == 'KeLeaveGuardedRegion': assert self.guarded; self.guarded = False
        elif name == 'KeReadStateEvent': ret = self.r(r[0] + 4)
        elif name == 'KeClearEvent': assert r[0] == self.power_at(); self.w(r[0] + 4, 0)
        elif name == 'PoSetPowerState': assert r[:3] == [self.fdo, 1, self.d]
        elif name == 'PoRequestPowerIrp':
            assert r[:2] == [self.fdo, 2] and r[2] in (1, 4) and arg(1) == 0 and not self.queue; assert r[2] != self.d, 'already there'
            if name in self.refuse: ret = 0xC000009A
            elif self.late: self.queue.append((r[2], r[3], arg(0))); ret = PENDING
            else: self.request((r[2], r[3], arg(0)), PENDING); return
        elif name == 'PoCallDriver' and r[1] in self.owned:
            assert r[0] == self.pdo; self.lower_calls += 1; own, sl = self.owned[r[1]], self.r(r[1] + 0x60)
            kind, state = self.r(own + 0xC), self.r(own + 0x10)
            if kind == 0: self.asked = self.d; self.system = state
            if sl == own: ret = 0; assert kind == 0 and uc.mem_read(own + 3, 1)[0] & 1 and uc.mem_read(own - 0x28 + 3, 1)[0] == 0xE0; irp = r[1]; \
                self.enter(self.r(own - 8), (self.fdo, irp, self.r(own - 4)), lambda st: (self.done.append('S') if st != 0xC0000016 else None, PENDING)[1]); return
            assert sl == own + 0x28; self.done.append('S' if kind == 0 else 'D')
        elif name in ('IofCallDriver', 'PoCallDriver'):
            assert r[0] == self.pdo; self.lower_calls += 1; sl = self.r(r[1] + 0x60)
            if sl == self.sl:                             # skipped down, our stack location again
                pass
            else:                                         # START: complete it now, through our routine
                fn, ctx = self.r(sl - 0x28 + 0x20), self.r(sl - 0x28 + 0x24); self.w(r[1] + 0x18, self.lower_status)
                assert uc.mem_read(sl - 0x28 + 3, 1)[0] == 0xE0; self.w(ctx + 4, 1); assert fn & 1
                ret = PENDING
            if sl == self.sl: ret = 0
        elif name == 'IofCompleteRequest' and r[0] in self.owned: assert self.d == 4; self.done.append('S')
        elif name == 'IofCompleteRequest': assert not self.locked; self.done.append((self.r(r[0] + 0x18), self.r(r[0] + 0x1C)))
        elif name in ('PoStartNextPowerIrp', 'RtlFreeUnicodeString'): pass
        else: raise AssertionError(name)
        uc.reg_write(R[0], ret)
    def lock_at(self): return self.ext + 28
    def power_at(self): return self.ext + 44

    # requests
    def irp_to(self, major, minor=0, params=(), buf=0, fo=0):
        keep = self.next
        self.sl = self.alloc(bytes(0x50)) + 0x28; irp = self.alloc(bytes(0x70))
        self.uc.mem_write(self.sl, bytes([major, minor])); self.w(self.sl + 8, *(list(params) + [0] * 4)[:4]); self.w(self.sl + 0x1C, fo)
        self.w(irp + 0x0C, buf); self.w(irp + 0x60, self.sl); n = len(self.done)
        if minor or major != 0x1B: self.sl += 0           # a skipped request reaches the lower driver with Stack + 1
        real = self.sl; self.sl = real + 0x28
        st = self.call(self.r(self.drv + 0x38 + 4 * major), self.fdo, irp)
        self.next = keep
        return st, [x for x in self.done[n:] if x != 'D']
    def sleep(self, state=6):                             # 6 = shutdown, 1 = working
        n = len(self.done); irp = self.power_irp(0, state); st = self.call(self.r(self.drv + 0x38 + 4 * 0x16), self.fdo, irp)
        assert self.done[n:].count('S') == 1 and self.system == state, 'the system request must end, once'; return st
    def add(self): return self.call(self.r(self.r(self.drv + 0x18) + 4), self.drv, self.pdo)
    def start(self, items=((0x84, 2, 3, 0),)):
        self.d = 1; res = struct.pack('<IIIHHI', 1, 15, 0, 1, 1, len(items)) + b''.join(struct.pack('<BBHBBHII', t, 0, 0, c, 0xC1, 0, lo, hi) for t, c, lo, hi in items)
        return self.irp_to(0x1B, 0, (0, self.alloc(res)))[0]
    def set(self, state, power=100, fo=0xA, size=0x30, count=1, ident=0):
        b = self.alloc(struct.pack('<3I9I', 0x30, 1, count, ident, 2, power, 0, 0, 0, 0, 0, state))
        st, done = self.irp_to(0x0E, 0, (0, size, SET), b, fo); assert done == [(st, 0)]; return st
    def get(self, size=0x30):
        b = self.alloc(b'\xEE' * 0x30); st, done = self.irp_to(0x0E, 0, (size, 0, GET), b, 0xA)
        assert done == [(st, 0 if st else 0x30)]; return st, struct.unpack('<12I', self.uc.mem_read(b, 0x30))
    def up(self): assert self.add() == OK and self.start() == OK; self.ops.clear(); return self
    def pulse(self, ms, power=100): assert self.set(1, power) == OK; self.now += ms * MS; assert self.set(0) == OK; return (self.turning[-1][1] - self.turning[-1][0]) / MS


n = 0
def check(what, ok):
    global n
    n += 1
    if not ok: print('FAILED:', what); sys.exit(1)

for pending in (False, True):
    new = lambda: Phone(pending)
    p = new(); check('add device', p.add() == OK and p.attached and p.r(p.fdo + 0x1C) == 0x2000)
    check('start', p.start(((3, 0, 0, 0), (0x84, 2, 0x1234ABCD, 0x9))) == OK and p.iface == 1)
    check('bus path', p.path == r'\Device\RESOURCE_HUB' + '\\000000091234abcd')
    check('setup as in the Android device tree', all(p.reg[k] == v for k, v in SETUP.items()) and not p.turning and not p.reg[0x70] and not p.reg[0x46])
    p = new().up()
    for ms in (0, 1, 35, 40, 79): check('short pulse %d' % ms, p.pulse(ms) == 80)
    for ms in (80, 100, 300, 1000): check('long pulse %d' % ms, p.pulse(ms) == ms)
    check('off means all off', [p.reg[x] for x in (0x70, 0x46, 0x51)] == [0, 0, 0])
    p.ops.clear(); p.set(1); check('voltage first, then power, then play', p.ops == [('R', 0x4C, 1), ('R', 0x0A, 0), ('W', 0x51, 0x2E), ('W', 0x46, 0x80), ('W', 0x70, 0x80)])
    p.ops.clear(); check('stronger or weaker while running', p.set(1, 50) == OK and p.ops == [('W', 0x51, 24)] and len(p.turning) == 10)
    p.now += 90 * MS; p.set(3); check('sleep switches off', not p.running())
    for power in range(1, 101):
        p.pulse(80, power); v = p.turning[-1][2]; check('strength %d' % power, v & 1 == 0 and 1 <= v >> 1 <= 23 and abs((v >> 1) - 23 * power / 100) < 1)
    p.set(1, 5000); check('strength is limited', p.reg[0x51] == 46); check('strength 0 is off', p.set(1, 0) == OK and not p.running())
    k = len(p.ops); check('off twice', p.set(0) == OK and len(p.ops) == k); check('blink ignored', p.set(2) == OK and len(p.ops) == k)
    p.set(1, 80); st, g = p.get(); check('state reported', st == OK and g == (0x30, 1, 1, 0, 2, 80, 0, 0, 0, 0, 0, 1)); p.set(0); check('state off', p.get()[1][-1] == 0)
    for bad in (dict(size=0x2F), dict(size=0), dict(count=0), dict(count=2), dict(ident=1)): check('bad request %s' % bad, p.set(1, **bad) == 0xC000000D)
    check('bad state', p.set(9) == 0xC000000D); check('short answer buffer', p.get(0x2F)[0] == 0xC0000023)
    check('no buffer', p.irp_to(0x0E, 0, (0, 0x30, SET))[0] == 0xC000000D); check('unknown command', p.irp_to(0x0E, 0, (0, 0, 0x228004))[0] == 0xC0000010)
    # programs that end
    p.set(1, fo=0xB); p.now += 500 * MS; p.irp_to(0x12, fo=0xA); check('another program ends: keeps running', p.running())
    p.irp_to(0x12, fo=0xB); check('its program ends: off', not p.running()); check('open and close', p.irp_to(0)[0] == OK and p.irp_to(2)[0] == OK)
    # short circuit
    p.reg[0x0A] = 8; check('short circuit cleared once', p.pulse(100) == 100 and p.ops.count(('W', 0x59, 1)) == 1)
    p = new().up(); tries = 0
    for _ in range(9):
        p.reg[0x0A] = 8; tries += p.set(1) == OK; p.reg[0x0A] = 8; p.now += 90 * MS; p.set(0)
    check('gives up on a lasting short circuit', tries == 3 and p.ops.count(('W', 0x59, 1)) == 3)
    p.reg[0x0A] = 0; check('works again when it is gone', p.pulse(90) == 90)
    # bus errors
    for i in range(5):
        p = new().up(); p.fail = {i: 1}; check('failed step %d of on: error, motor off' % i, p.set(1) == 0xC0000185 and not p.running() and not p.reg[0x70] and not p.reg[0x46])
        p.fail = {}; check('and the next one works', p.pulse(100) == 100)
    for reg in (0x70, 0x46, 0x51):
        p = new().up(); p.set(1); p.now += 90 * MS; p.fail = {('W', reg): 1}; check('failed off', p.set(0) == 0xC0000185)
        check('the rest is still done', all(p.reg[x] == 0 for x in (0x70, 0x46, 0x51) if x != reg))
        p.fail = {}; check('off again', p.set(0) == OK and [p.reg[x] for x in (0x70, 0x46, 0x51)] == [0, 0, 0])
    p = new().up(); p.brake = 99; p.set(1); p.waits.clear(); p.set(0); check('stuck brake does not hang', sum(p.waits) == 130 * MS and not p.reg[0x46])
    # start and stop
    for what in ('ZwOpenFile', 'ObReferenceObjectByHandle', 'IoSetDeviceInterfaceState', 'IoBuildDeviceIoControlRequest'):
        p = new(); p.add(); p.refuse = {what}; check('start without ' + what, p.start() >> 30 == 3 and not p.open and p.set(1) == 0xC00000A3)
        p.refuse = set(); check('second start', p.start() == OK and p.pulse(90) == 90)
    p = new(); p.refuse = {'IoAttachDeviceToDeviceStack'}; check('no stack', p.add() == 0xC000000E and p.deleted)
    p = new(); p.add(); check('no bus resource', p.start(()) == 0xC000000E and not p.open); p.reg[5] = 8; check('other hardware: nothing written', p.start() == 0xC000000E and not any(o[0] == 'W' for o in p.ops) and not p.open)
    p = new(); p.add(); p.lower_status = 0xC0000001; check('lower driver failed', p.start() == 0xC0000001 and not p.open)
    for i in range(18): p = new(); p.add(); p.fail = {i: 1}; check('failed setup step %d' % i, p.start() == 0xC0000185 and not p.open and p.iface is None)
    for minor in (4, 0x17):
        p = new().up(); p.set(1); p.irp_to(0x1B, minor); check('stop while running', not p.running() and not p.open and p.iface == 0 and p.set(1) == 0xC00000A3)
        check('state still answers', p.get()[0] == OK); p.irp_to(0x12, fo=0xA); p.irp_to(0x1B, 2); check('then remove', p.deleted and not p.attached)
    p = new().up(); p.set(1); p.irp_to(0x1B, 2); check('remove', p.deleted and not p.open and not p.reg[0x70])
    p = new().up(); k = p.lower_calls; p.irp_to(0x16, 2); p.irp_to(0x17); p.irp_to(0x1B, 9); check('everything else goes down', p.lower_calls == k + 3)
    # power: D0 only while the motor runs
    p = new(); p.add(); p.start(); check('D3 after start', p.d == 4 and p.power == [4])
    p.set(1); check('D0 while running', p.d == 1 and p.running()); p.now += 90 * MS; p.set(0); check('D3 after', p.d == 4 and p.power == [4, 1, 4])
    p.power.clear(); p.set(0); p.set(2); p.set(9); p.get(); p.irp_to(0); p.irp_to(0x12, fo=0xA); check('no power for nothing', p.power == [])
    p.set(1, fo=0xB); p.irp_to(0x12, fo=0xB); check('D3 when its program ends', p.d == 4 and not p.running())
    p = new(); p.lost = True; p.up(); check('setup again if D3 lost it', p.pulse(100) == 100 and {('W', k, v) for k, v in SETUP.items()} < set(p.ops) and p.ops.index(('W', 0x4C, 1)) < p.ops.index(('W', 0x70, 0x80)))
    p = new().up(); p.refuse = {'PoRequestPowerIrp'}; check('no D0: error', p.set(1) == 0xC000009A and not p.ops); p.refuse = set(); check('and the next one works', p.pulse(90) == 90)
    p = new().up(); p.set(1); p.now += 90 * MS; p.refuse = {'PoRequestPowerIrp'}; check('no D3: motor off anyway', p.set(0) == OK and not p.running() and p.d == 1)
    p.refuse = set(); check('D3 next time', p.pulse(90) == 90 and p.d == 4)
    for i in range(5): p = new().up(); p.fail = {i: 1}; p.set(1); check('D3 after failed step %d' % i, p.d == 4)
    # sleep and shutdown
    for state in (2, 4, 5, 6):
        p = new().up(); t = p.now; p.sleep(state); check('shutdown, idle: at once, in D3 before', p.asked == 4 and p.d == 4 and p.now == t and not p.ops)
        check('no pulse after it', p.set(1) == 0xC00000A3 and not p.ops and p.d == 4); p.irp_to(0x12, fo=0xA)
        p.sleep(1); check('working again: still D3', p.d == 4 and p.pulse(90) == 90)
        p = new().up(); p.set(1); p.sleep(state); check('shutdown while running: off, D3', not p.running() and p.d == 4 and p.power == [4, 1, 4] and p.reg[0x46] == 0)
        check('refused, then remove', p.set(1) == 0xC00000A3 and p.irp_to(0x1B, 2) and p.deleted)
        p = new().up(); p.set(1); p.refuse = {'PoRequestPowerIrp'}; p.sleep(state); check('shutdown, D3 refused: still ends', not p.running())
        p = new().up(); p.set(1); p.fail = {('W', 0x70): 1}; p.sleep(state); k = len(p.ops); p.irp_to(0x12, fo=0xA); p.irp_to(0x1B, 2); check('failed off: bus left alone after', p.d == 4 and len(p.ops) == k and p.deleted)
    p = new().up(); p.lock_busy = True; t = p.now; p.sleep(6); check('shutdown does not wait for a stuck request', p.now - t == 3000 * MS)
    p = new(); p.add(); p.sleep(6); check('shutdown before start', p.system == 6)
    # a bus that does not answer
    p = new().up(); p.hang = 99; t = p.now; check('silent bus: error', p.set(1) == 0xC0000120 and p.cancelled and p.now - t <= 3000 * MS and p.d == 4)
    p.hang = 0; check('and the next one works', p.pulse(90) == 90)
    p = new().up(); p.set(1); p.now += 90 * MS; p.hang = 99; t = p.now; check('silent bus while off', p.set(0) == 0xC0000120 and p.now - t <= 3000 * MS)
    t = p.now; p.sleep(6); check('shutdown with a silent bus', p.now - t <= 3000 * MS and p.d == 4)
print('%d checks passed' % n)
