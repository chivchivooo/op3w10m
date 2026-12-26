"""Loader, memory and kernel stubs for test_ufs_sleep.py."""
import re, struct, random, sys, os
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UcError
from unicorn.arm_const import *

H = os.path.dirname(os.path.abspath(__file__))
OP3 = os.path.abspath(os.environ.get('OP3TOUCH_SYS', os.path.join(H, '..', 'op3touch.sys')))
MAP = os.path.splitext(OP3)[0] + '.map'
MUTEX = 0
OP3_B, STUB, HEAP, STACK = 0x9A000000, 0x70000000, 0x80000000, 0x81F00000
R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
random.seed(21)

uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | (0xF << 20))
uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
uc.mem_map(STUB, 0x10000); uc.mem_map(HEAP, 0x2000000)
w32 = lambda a, *v: uc.mem_write(a, struct.pack('<%dI' % len(v), *[x & 0xFFFFFFFF for x in v]))
r32 = lambda a: struct.unpack('<I', uc.mem_read(a, 4))[0]
rn = lambda a, n: struct.unpack('<%dI' % n, uc.mem_read(a, 4 * n))

heap = HEAP + 0x1000
def alloc(n, data=None):
    global heap
    heap = (heap + 23) & ~7
    a = heap; w32(a - 4, n); uc.mem_write(a, b'\0' * n)
    if data: uc.mem_write(a, data)
    heap += n
    return a
cstr = lambda s: alloc(len(s) + 1, s.encode() + b'\0')

stubs, handlers, calls = {}, {}, []
def stub(name):
    if name not in stubs:
        a = STUB + 0x100 + 8 * len(stubs)
        uc.mem_write(a, b'\x70\x47\x70\x47'); stubs[name] = a; handlers[a] = name
    return stubs[name] | 1
datas = {}
def load(path, base):
    pe = pefile.PE(path)
    imp = [(i.address - pe.OPTIONAL_HEADER.ImageBase, i.name.decode()) for d in pe.DIRECTORY_ENTRY_IMPORT for i in d.imports if i.name]
    pe.relocate_image(base)
    # pefile only handles x86 style relocs reliably: do the Thumb MOV32 ones (type 7) by hand
    img = bytearray(pe.get_memory_mapped_image()); size = pe.OPTIONAL_HEADER.SizeOfImage
    raw = pefile.PE(path); img = bytearray(raw.get_memory_mapped_image()); img += bytes(size - len(img))
    delta = (base - raw.OPTIONAL_HEADER.ImageBase) & 0xFFFFFFFF; kinds = {}
    for b in raw.DIRECTORY_ENTRY_BASERELOC:
        for e in b.entries:
            kinds[e.type] = kinds.get(e.type, 0) + 1
            if e.type == 3:
                v = struct.unpack_from('<I', img, e.rva)[0]; struct.pack_into('<I', img, e.rva, (v + delta) & 0xFFFFFFFF)
            elif e.type == 7:
                h = list(struct.unpack_from('<4H', img, e.rva))
                g = lambda a, c: ((a & 15) << 12) | ((a >> 10 & 1) << 11) | ((c >> 12 & 7) << 8) | (c & 255)
                v = (g(h[0], h[1]) | g(h[2], h[3]) << 16) + delta & 0xFFFFFFFF
                def p(a, c, x): return (a & 0xFBF0) | (x >> 12) | ((x >> 11 & 1) << 10), (c & 0x8F00) | ((x >> 8 & 7) << 12) | (x & 255)
                h[0], h[1] = p(h[0], h[1], v & 0xFFFF); h[2], h[3] = p(h[2], h[3], v >> 16)
                struct.pack_into('<4H', img, e.rva, *h)
            elif e.type: raise SystemExit('reloc type %d' % e.type)
    uc.mem_map(base, (size + 0xFFF) & ~0xFFF); uc.mem_write(base, bytes(img))
    for rva, name in imp:
        if name in ('PsLoadedModuleList', 'PsLoadedModuleResource'):
            datas.setdefault(name, alloc(64)); w32(base + rva, datas[name])
        else: w32(base + rva, stub(name))
    return size, kinds
op3_size, k1 = load(OP3, OP3_B)
sym = {m.group(1): int(m.group(2), 16) - 0x10000 + OP3_B for m in re.finditer(r'^\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})', open(MAP).read(), re.M)}

mapped, bad_probe, regvals, kernel = [(HEAP, HEAP + 0x2000000), (OP3_B, OP3_B + op3_size)], [0], {}, {'t': 10**10, 'lock': 0, 'log': []}
valid = lambda a: any(x <= a < y for x, y in mapped)
def ret(v=0, hi=None):
    uc.reg_write(UC_ARM_REG_R0, v & 0xFFFFFFFF)
    if hi is not None: uc.reg_write(UC_ARM_REG_R1, hi)
    uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
def wstr(a):
    s = b''
    while True:
        c = bytes(uc.mem_read(a, 2)); a += 2
        if c == b'\0\0': return s.decode('utf-16le')
        s += c
io = {0x290000: None, 0x68000: None, 0x341000: None}
def on_import(name):
    a = [uc.reg_read(x) for x in R]; sp = uc.reg_read(UC_ARM_REG_SP); calls.append(name)
    if name == 'MmIsAddressValid':
        ok = valid(a[0]); bad_probe[0] += not ok; return ret(ok)
    if name in ('KeQueryInterruptTimePrecise', 'KeQueryInterruptTime'):
        kernel['t'] += 1000; return ret(kernel['t'], kernel['t'] >> 32)
    if name == 'KeWaitForSingleObject':
        assert a[0] == MUTEX and kernel['lock'] == 0, 'unexpected wait'; kernel['lock'] = 1; return ret(0)
    if name == 'KeReleaseMutex':
        assert a[0] == MUTEX and kernel['lock'] == 1; kernel['lock'] = 0; return ret(0)
    if name == 'KeEnterCriticalRegion': kernel['log'].append('enter'); return ret()
    if name == 'KeLeaveCriticalRegion': kernel['log'].append('leave'); return ret()
    if name == 'ExAcquireResourceSharedLite': assert a[0] == datas['PsLoadedModuleResource']; kernel['log'].append('acq'); return ret(1)
    if name == 'ExReleaseResourceLite': assert a[0] == datas['PsLoadedModuleResource']; kernel['log'].append('rel'); return ret()
    if name == 'MmMapIoSpaceEx':
        assert a[0] in io and a[1] == 0 and a[3] == 0x202, 'mapping %x' % a[0]; assert a[2] == (0x1000 if a[0] == 0x290000 else 0x4000); return ret(io[a[0]])
    if name == 'RtlInitUnicodeString': w32(a[0], 0, a[1]); return ret()
    if name == 'ZwCreateKey': w32(a[0], 0x44); return ret(0)
    if name == 'ZwSetValueKey':
        d, n = struct.unpack('<2I', uc.mem_read(sp, 8)); regvals[wstr(r32(a[1] + 4))] = bytes(uc.mem_read(d, n)); return ret(0)
    if name in ('ZwFlushKey', 'ZwClose', 'KeSetEvent'): return ret(0)
    if name in ('memcpy_s', 'memmove_s'): uc.mem_write(a[0], bytes(uc.mem_read(a[2], a[3]))); return ret(0)
    if name in ('memcpy', 'memmove'): uc.mem_write(a[0], bytes(uc.mem_read(a[1], a[2]))); return ret(a[0])
    if name == 'memset': uc.mem_write(a[0], bytes([a[1] & 255]) * a[2]); return ret(a[0])
    if name in ('strlen', 'strnlen', 'strncmp', 'strcmp'):
        z = lambda q, n=1 << 16: bytes(uc.mem_read(q, 256)).split(b'\0')[0][:n]
        if name == 'strlen': return ret(len(z(a[0])))
        if name == 'strnlen': return ret(len(z(a[0], a[1])))
        x, y = z(a[0], a[2] if name == 'strncmp' else 256), z(a[1], a[2] if name == 'strncmp' else 256); return ret((x > y) - (x < y))
    raise RuntimeError('import called: ' + name)
hooks = {}
def on_code(u, addr, size, _):
    if addr in handlers: on_import(handlers[addr])
    elif addr in hooks: hooks[addr]()
uc.hook_add(UC_HOOK_CODE, on_code)
def on_bad(u, t, addr, size, val, _):
    print('BAD ACCESS at pc %x addr %x' % (u.reg_read(UC_ARM_REG_PC), addr)); return False
uc.hook_add(UC_HOOK_MEM_INVALID, on_bad)
END = STUB + 0x10
uc.mem_write(END, b'\x70\x47' * 4)
def call(va, *args, extra=()):
    sp = STACK - 0x100 - 4 * len(extra)
    uc.reg_write(UC_ARM_REG_SP, sp)
    if extra: w32(sp, *extra)
    for x, v in zip(R, args): uc.reg_write(x, v & 0xFFFFFFFF)
    uc.reg_write(UC_ARM_REG_LR, END | 1)
    uc.emu_start(va | 1, END, timeout=60 * 1000000)
    assert uc.reg_read(UC_ARM_REG_PC) == END, 'stopped at %x' % uc.reg_read(UC_ARM_REG_PC)
    return uc.reg_read(UC_ARM_REG_R0)
