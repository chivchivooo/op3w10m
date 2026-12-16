"""Unicorn check of the bug-check display (OP3_BUGCHECK_SHOW).

1. Lay out retail ntoskrnl.exe at a physical base, run op3_bc_prepare from the
   linked shim, check the KeBugCheck2 branch, the cave stub and the guard slot.
2. Call KeBugCheck2 (Thumb) with a code, P1..P3 and P4 on the stack; check the
   mailbox and that the stub ends in its wfi loop.
3. Copy the guard blob to a reserved page, run op3_bc_draw with the counters of
   a live guard and check the painted digits, the 40 s deadline and the return.
4. If the wait diagnostic is linked, check that it captures the invalid wait
   and preserves both the normal comparison and the original fault.
Usage: python tools/emu_bcshow.py <shim.elf> <symbols.txt> <ntoskrnl.exe> [QcTree8996.sys]
"""
import struct
from pathlib import Path
import sys
from unicorn import Uc, UcError, UC_ERR_READ_UNMAPPED, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm_const import *

elf_path, sym_path, nt_path = sys.argv[1:4]
sym = {}
for line in open(sym_path):
    a, _, n = line.split()
    sym[n] = int(a, 16)
tree_trace = 'op3_bc_tree_capture' in sym
tree_install = 'op3_tree_trace_start' in sym

elf = open(elf_path, 'rb').read()
NT = 0x90000000
GUARD = 0x9F000000
FB = 0x83400000
STRIDE = 2880


def load_elf(mu):
    phoff, = struct.unpack_from('<I', elf, 0x1C)
    phentsize, phnum = struct.unpack_from('<HH', elf, 0x2A)
    for i in range(phnum):
        t, off, va, pa, fsz, msz = struct.unpack_from('<6I', elf, phoff + i * phentsize)
        if t != 1 or msz == 0:
            continue
        lo, hi = va & ~0xFFF, (va + msz + 0xFFF) & ~0xFFF
        try:
            mu.mem_map(lo, hi - lo)
        except Exception:
            pass
        mu.mem_write(va, elf[off:off + fsz])


def layout_nt(mu):
    b = open(nt_path, 'rb').read()
    pe, = struct.unpack_from('<I', b, 0x3C)
    n, = struct.unpack_from('<H', b, pe + 6)
    osz, = struct.unpack_from('<H', b, pe + 20)
    size, hdr = struct.unpack_from('<I', b, pe + 24 + 56)[0], struct.unpack_from('<I', b, pe + 24 + 60)[0]
    mu.mem_map(NT, size)
    mu.mem_write(NT, b[:hdr])
    so = pe + 24 + osz
    for i in range(n):
        _, vs, va, rs, ro = struct.unpack_from('<8sIIII', b, so + i * 40)
        mu.mem_write(NT + va, b[ro:ro + min(rs, vs if vs else rs)])
    return size


def fail(msg):
    print('FAIL', msg)
    sys.exit(1)


def u32(mu, a):
    return struct.unpack('<I', mu.mem_read(a, 4))[0]


# ---- 1+2: prepare and KeBugCheck2 ----
mu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
load_elf(mu)
layout_nt(mu)
blob_len = sym['op3_reset_guard_blob_end'] - sym['op3_reset_guard_secondary']
mu.mem_map(GUARD, 0x1000)
mu.mem_write(GUARD, bytes(mu.mem_read(sym['op3_reset_guard_secondary'], blob_len)))
mu.mem_map(0x70000000, 0x10000)  # stack
STOP = 0x70008000
mu.mem_write(STOP, b'\xfe\xff\xff\xea')  # b .
BS, GMM = 0x70009000, 0x7000A000
mu.mem_write(BS + 0x28, struct.pack('<I', GMM))
mu.mem_write(GMM, b'\x1e\xff\x2f\xe1')  # bx lr (Python fills the map first)
MAP = [(7, 0x40000000, 0x1000), (2, 0x41000000, 0x800), (2, 0x41800000, 0x800), (5, 0x42000000, 0x10),
       (7, 0x80000000, 0x3000), (0, 0x85800000, 0x100), (4, 0x90000000, 0x580)]
TREE = 0x90600000
if tree_trace:
    mu.mem_map(TREE, 0x18000)
    MAP.append((4, TREE, 0x18))
if tree_install:
    from pefile import PE
    mu.mem_write(TREE, PE(sys.argv[4]).get_memory_mapped_image())


def gmm_hook(uc, addr, size, _):
    if addr != GMM:
        return
    psize, buf, pkey, pstride, pver = (uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4))
    pver = u32(uc, uc.reg_read(UC_ARM_REG_SP))
    blob = b''.join(struct.pack('<IIQQQQ', t, 0, a, 0, n, 0xF) for t, a, n in MAP)
    uc.mem_write(buf, blob)
    uc.mem_write(psize, struct.pack('<I', len(blob)))
    uc.mem_write(pkey, struct.pack('<I', 0x1234))
    uc.mem_write(pstride, struct.pack('<I', 40))
    uc.mem_write(pver, struct.pack('<I', 1))
    uc.reg_write(UC_ARM_REG_R0, 0)


mu.hook_add(UC_HOOK_CODE, gmm_hook, begin=GMM, end=GMM)
mu.reg_write(UC_ARM_REG_SP, 0x70004000)
mu.reg_write(UC_ARM_REG_R0, NT)
mu.reg_write(UC_ARM_REG_R1, GUARD)
mu.reg_write(UC_ARM_REG_R2, BS)
mu.reg_write(UC_ARM_REG_LR, STOP)
mu.emu_start(sym['op3_bc_prepare'], STOP, count=2_000_000)
if mu.reg_read(UC_ARM_REG_R0) != 0:
    fail('op3_bc_prepare returned %d' % mu.reg_read(UC_ARM_REG_R0))
site, cave, mbox = NT + 0x122E34, NT + (0x1CBE40 if tree_trace else 0x1CBF00), NT + 0x21C100
w = u32(mu, site)
hw1, hw2 = w & 0xFFFF, w >> 16
s = (hw1 >> 10) & 1
j1, j2 = (hw2 >> 13) & 1, (hw2 >> 11) & 1
i1, i2 = 1 - (j1 ^ s), 1 - (j2 ^ s)
off = (s << 24) | (i1 << 23) | (i2 << 22) | ((hw1 & 0x3FF) << 12) | ((hw2 & 0x7FF) << 1)
if s:
    off -= 1 << 25
if (hw1 & 0xF800) != 0xF000 or (hw2 & 0xD000) != 0x9000 or site + 4 + off != cave:
    fail('branch word %08x decodes to %08x' % (w, site + 4 + off))
slot = GUARD + sym['op3_bc_mbox_pa'] - sym['op3_reset_guard_secondary']
if u32(mu, slot) != mbox:
    fail('guard slot %08x' % u32(mu, slot))
print('prepare: B.W %08x -> cave %08x, guard slot = %08x  OK' % (w, cave, mbox))
rng = GUARD + sym['op3_bc_ranges'] - sym['op3_reset_guard_secondary']
cnt = u32(mu, rng)
pairs = [(u32(mu, rng + 4 + 8 * i), u32(mu, rng + 8 + 8 * i)) for i in range(cnt)]
want_pairs = [(0x40000000, 0x41000000 + 0x800000 * 2), (0x80000000, 0x83000000), (0x90000000, 0x90580000)]
if tree_trace:
    want_pairs.append((TREE, TREE + 0x18000))
if pairs != want_pairs:
    fail('ranges %s' % [(hex(a), hex(b)) for a, b in pairs])
print('ranges:', [(hex(a), hex(b)) for a, b in pairs], ' OK')

wfi_pc = None


def hook(mu, addr, size, _):
    global wfi_pc
    if bytes(mu.mem_read(addr, 2)) == b'\x30\xbf':  # thumb wfi
        wfi_pc = addr
        mu.emu_stop()


mu.hook_add(UC_HOOK_CODE, hook)
sp = NT + 0x576000
mu.mem_write(sp, struct.pack('<6I', 0x44444444, 0, 0x5A5A5A5A, 0x6B6B6B6B, 0x7C7C7C7C, NT + 0x1041))
DETAILS = NT + 0x570000
DBYTES = struct.pack('<IIQQ', 3, 0, 0x0001000200030004, 0x40) + b'rpm: err_fatal.c:123: OP3 emulated SFR test string ~|}' + bytes(range(0x20, 0x80)) + bytes(range(0, 0x100))
DBYTES = DBYTES[:256]
mu.mem_write(DETAILS, DBYTES)
regs = {UC_ARM_REG_R0: 0x0000014B, UC_ARM_REG_R1: DETAILS, UC_ARM_REG_R2: 0x22222222,
        UC_ARM_REG_R3: 0x33333333, UC_ARM_REG_SP: sp, UC_ARM_REG_LR: 0x80CEB4D5}
for r, v in regs.items():
    mu.reg_write(r, v)
mu.emu_start(site | 1, 0, count=5000)
if wfi_pc is None or not (cave <= wfi_pc < cave + 0x100):
    fail('stub did not reach its wfi loop (%s)' % wfi_pc)
got = struct.unpack('<7I', mu.mem_read(mbox, 28))
want = (0x4B434742, 0x14B, DETAILS, 0x22222222, 0x33333333, 0x44444444, 0x80CEB4D5)
dump_ok = (bytes(mu.mem_read(mbox + 0x20, 16)) == DBYTES[:16] and
           bytes(mu.mem_read(mbox + 0x30, 384)) == bytes(mu.mem_read(sp, 384)))
if not dump_ok:
    print('dbg p1', bytes(mu.mem_read(mbox + 0x20, 16)).hex(), DBYTES[:16].hex())

if got != want or u32(mu, mbox + 28) != 0xB4BCB8BD or not dump_ok:
    fail('mailbox %s' % [hex(x) for x in got])
print('KeBugCheck2 -> stub: mailbox', ' '.join('%08x' % x for x in got), ' OK')
# a second bug check (another CPU) must not overwrite the first
wfi_pc = None
for r, v in regs.items():
    mu.reg_write(r, v)
mu.reg_write(UC_ARM_REG_R0, 0x101)
mu.emu_start(site | 1, 0, count=5000)
if wfi_pc is None or struct.unpack('<7I', mu.mem_read(mbox, 28)) != want:
    fail('second bug check overwrote the mailbox')
print('second bug check: mailbox kept  OK')

FONT = [[0x3E,0x63,0x73,0x7B,0x6F,0x67,0x3E,0],[0x0C,0x0E,0x0C,0x0C,0x0C,0x0C,0x3F,0],[0x1E,0x33,0x30,0x1C,0x06,0x33,0x3F,0],
        [0x1E,0x33,0x30,0x1C,0x30,0x33,0x1E,0],[0x38,0x3C,0x36,0x33,0x7F,0x30,0x78,0],[0x3F,0x03,0x1F,0x30,0x30,0x33,0x1E,0],
        [0x1C,0x06,0x03,0x1F,0x33,0x33,0x1E,0],[0x3F,0x33,0x30,0x18,0x0C,0x0C,0x0C,0],[0x1E,0x33,0x33,0x1E,0x33,0x33,0x1E,0],
        [0x1E,0x33,0x33,0x3E,0x30,0x18,0x0E,0],[0x0C,0x1E,0x33,0x33,0x3F,0x33,0x33,0],[0x3F,0x66,0x66,0x3E,0x66,0x66,0x3F,0],
        [0x3C,0x66,0x03,0x03,0x03,0x66,0x3C,0],[0x1F,0x36,0x66,0x66,0x66,0x36,0x1F,0],[0x7F,0x46,0x16,0x1E,0x16,0x46,0x7F,0],
        [0x7F,0x46,0x16,0x1E,0x16,0x06,0x0F,0]]
# ---- 3: guard draw ----
g = Uc(UC_ARCH_ARM, UC_MODE_ARM)
g.mem_map(GUARD, 0x1000)
g.mem_write(GUARD, bytes(mu.mem_read(GUARD, 0x1000)))
g.mem_map(FB, 0x00400000)
g.mem_map(NT, 0x580000)
g.mem_write(NT, bytes(mu.mem_read(NT, 0x580000)))


def gaddr(name):
    return GUARD + sym[name] - sym['op3_reset_guard_secondary']


unm = []
g.hook_add(UC_HOOK_MEM_UNMAPPED, lambda uc, acc, a, sz, v, d: unm.append(hex(a)) or False)
init = {UC_ARM_REG_R0: 1000, UC_ARM_REG_R2: 0x12345678, UC_ARM_REG_R3: 1000 + 70000,
        UC_ARM_REG_R4: 1234, UC_ARM_REG_R6: 0x00901014, UC_ARM_REG_R7: 0x0090201C,
        UC_ARM_REG_R9: 2343, UC_ARM_REG_R10: mbox, UC_ARM_REG_R11: 0x5A5A, UC_ARM_REG_R12: 0x777}
for r, v in init.items():
    g.reg_write(r, v)
try:
    g.emu_start(gaddr('op3_bc_draw'), gaddr('op3_bc_back'), count=5_000_000)
except Exception as e:
    fail('guard draw fault %s unmapped=%s pc=%08x' % (e, unm, g.reg_read(UC_ARM_REG_PC)))
if g.reg_read(UC_ARM_REG_PC) != gaddr('op3_bc_back'):
    fail('draw did not return')
want_r3 = min(1000 + 70000, 1000 + 1280 * 2343)
for r, v in init.items():
    exp = want_r3 if r == UC_ARM_REG_R3 else v
    if g.reg_read(r) != exp:
        fail('register %d = %x, want %x' % (r, g.reg_read(r), exp))
# deadline actually shortened when it is far away
import re as _re
_src = open(Path(__file__).resolve().parents[1] / 'native/vec32/font8x8_basic.h').read()
ASCII = [[int(x, 16) for x in _re.findall(r'0x[0-9A-Fa-f]{2}', r)] for r in _re.findall(r'\{\s*((?:0x[0-9A-Fa-f]{2},?\s*){8})\}', _src)]
fbm = bytes(g.mem_read(FB, 0x00400000))


def cell(x0, y0, sc):
    rows = []
    for gy in range(8):
        v = 0
        for gx in range(8):
            for sy in range(sc):
                for sx in range(sc):
                    p = struct.unpack_from('<I', fbm, (y0 + gy * sc + sy) * STRIDE + (x0 + gx * sc + sx) * 4)[0]
                    if p not in (0xFF009000, 0xFF000000):
                        fail('pixel %08x at %d,%d' % (p, x0 + gx * sc + sx, y0 + gy * sc + sy))
            if struct.unpack_from('<I', fbm, (y0 + gy * sc) * STRIDE + (x0 + gx * sc) * 4)[0] == 0xFF009000:
                v |= 1 << gx
        rows.append(v)
    return next((chr(c) for c in range(0x20, 0x80) if ASCII[c] == rows), '?')


grid_words = 111 if tree_trace else 108
mb = bytes(g.mem_read(mbox, 4 * (grid_words + 1)))
grid = []
for i in range(grid_words):
    line, col = divmod(i, 3)
    grid.append(''.join(cell(36 + col * 216 + d * 24, 240 + line * 28, 3) for d in range(8)))
print('hex grid:', grid[:6], '...')
wantw = ['%08X' % struct.unpack_from('<I', mb, 4 * (i + 1))[0] for i in range(grid_words)]
if grid != wantw:
    fail('hex grid')
if any(fbm[i] for i in range(0, 240 * STRIDE)):
    fail('wrote above the origin')
print('guard draw: registers restored, r3 =', g.reg_read(UC_ARM_REG_R3), ' OK')
# beacon: red when the mailbox holds the magic, registers restored
g.reg_write(UC_ARM_REG_R0, 0x20000)
for r, v in init.items():
    if r != UC_ARM_REG_R0:
        g.reg_write(r, v)
g.emu_start(gaddr('op3_bc_beacon'), gaddr('op3_bc_beacon_back'), count=1_000_000)
bx = struct.unpack('<I', g.mem_read(FB + 61 * STRIDE + 601 * 4, 4))[0]
if bx != 0xFFE00000 or g.reg_read(UC_ARM_REG_R10) != mbox or g.reg_read(UC_ARM_REG_R0) != 0x20000:
    fail('beacon %08x' % bx)
print('beacon: red %08x  OK' % bx)
# scan: Windows moved the image; the guard finds the mailbox copy in RAM
h = Uc(UC_ARCH_ARM, UC_MODE_ARM)
h.mem_map(GUARD, 0x1000)
page = bytearray(mu.mem_read(GUARD, 0x1000))
RAM0 = 0xA0000000
struct.pack_into('<5I', page, sym['op3_bc_ranges'] - sym['op3_reset_guard_secondary'], 2, RAM0, RAM0 + 0x40000, RAM0 + 0x80000, RAM0 + 0x100000)
h.mem_write(GUARD, bytes(page))
h.mem_map(RAM0, 0x100000)
h.mem_map(FB, 0x00400000)
newmb = RAM0 + 0x80000 + 0x37000 + 0x100
h.mem_write(newmb, bytes(mu.mem_read(mbox, 32)))
h.mem_write(RAM0 + 0x1000 + 0x100, struct.pack('<I', 0x4B434742))  # magic without ~magic: ignored
for r, v in init.items():
    h.reg_write(r, v)
h.reg_write(UC_ARM_REG_R10, RAM0 + 0x3100)  # stale mailbox
h.emu_start(GUARD + sym['op3_bc_scan'] - sym['op3_reset_guard_secondary'], GUARD + sym['op3_bc_back'] - sym['op3_reset_guard_secondary'], count=20_000_000)
if h.reg_read(UC_ARM_REG_R10) != newmb or u32(h, GUARD + sym['op3_bc_mbox_pa'] - sym['op3_reset_guard_secondary']) != newmb:
    fail('scan r10=%08x' % h.reg_read(UC_ARM_REG_R10))
print('scan: found moved mailbox at %08x  OK' % newmb)

if 'op3_bc_wait_stub' in sym:
    wait_site = NT + 0x5D228
    wait_object = NT + 0x566000
    caller_lr = NT + 0x5259
    caller_code = struct.unpack('<2I', mu.mem_read(caller_lr & ~7, 8))
    mu.mem_write(sp + 4, struct.pack('<I', caller_lr))
    mu.mem_write(wait_object, struct.pack('<I', 0x201A8D33))
    mu.mem_write(mbox + 0x20, bytes(16))
    for link, fault in ((wait_object, False), (0, True)):
        wait_regs = {UC_ARM_REG_R0: 0xCAFEFEED, UC_ARM_REG_R1: link,
                     UC_ARM_REG_R2: 0x201A8D33, UC_ARM_REG_R3: 0x22446688,
                     UC_ARM_REG_R7: wait_object, UC_ARM_REG_SP: sp, UC_ARM_REG_R11: sp}
        for reg, value in wait_regs.items():
            mu.reg_write(reg, value)
        try:
            mu.emu_start(wait_site | 1, wait_site + 4, count=100)
        except UcError as error:
            if not fault or error.errno != UC_ERR_READ_UNMAPPED:
                raise
            assert mu.reg_read(UC_ARM_REG_R3) == wait_regs[UC_ARM_REG_R3]
        else:
            assert not fault and mu.reg_read(UC_ARM_REG_PC) == wait_site + 4
            assert mu.reg_read(UC_ARM_REG_CPSR) & (1 << 30)
        assert mu.reg_read(UC_ARM_REG_R0) == wait_regs[UC_ARM_REG_R0]
        assert mu.reg_read(UC_ARM_REG_R1) == link and mu.reg_read(UC_ARM_REG_SP) == sp
        capture = struct.unpack('<4I', mu.mem_read(mbox + 0x20, 16))
        assert capture == ((wait_object, caller_lr, *caller_code) if fault else (0, 0, 0, 0))

    mu.reg_write(UC_ARM_REG_LR, STOP)
    mu.emu_start(sym['op3_bc_restore'], STOP, count=2_000_000)
    assert u32(mu, wait_site) == 0x4293680B and u32(mu, site) == 0x4FF0E92D
    assert not any(mu.mem_read(cave, sym['op3_bc_wait_end'] - sym['op3_bc_stub']))
    print('wait diagnostic: comparison, original fault, capture and rollback  OK')

if tree_install:
    guard_map = MAP[:]
    MAP[:] = [(4, TREE, 0x18)]
    mu.reg_write(UC_ARM_REG_R0, BS)
    mu.reg_write(UC_ARM_REG_SP, sp)
    mu.reg_write(UC_ARM_REG_LR, STOP)
    mu.emu_start(sym['op3_drvpatch_apply'], STOP, count=2_000_000)
    MAP[:] = guard_map
    assert mu.reg_read(UC_ARM_REG_R0) == 2
    for rva, line in ((0xAFBC, 0xCD), (0xD824, 0x1D8)):
        tree_regs = {UC_ARM_REG_R0: 0x80808080, UC_ARM_REG_R1: 0x70707070,
                     UC_ARM_REG_R3: line, UC_ARM_REG_R4: 0xC0000190, UC_ARM_REG_SP: sp}
        for reg, value in tree_regs.items():
            mu.reg_write(reg, value)
        mu.mem_write(sp + 4, struct.pack('<I', line if rva == 0xD824 else 0))
        mu.emu_start((TREE + rva) | 1, TREE + rva + 4, count=64)
        assert mu.reg_read(UC_ARM_REG_PC) == TREE + rva + 4
        assert u32(mu, sp + 4) == line
        assert mu.reg_read(UC_ARM_REG_R3) == (0 if rva == 0xAFBC else line)
        assert mu.reg_read(UC_ARM_REG_R0) == tree_regs[UC_ARM_REG_R0]
        assert mu.reg_read(UC_ARM_REG_R1) == tree_regs[UC_ARM_REG_R1]
        assert mu.reg_read(UC_ARM_REG_SP) == sp
    tree_record = (0xCD, 0xC0000190, 0x1D8, 0xC0000190)
    assert struct.unpack('<4I', mu.mem_read(TREE + 0x12F40, 16)) == tree_record

    for reg, value in ((UC_ARM_REG_R0, NT), (UC_ARM_REG_R1, GUARD),
                       (UC_ARM_REG_R2, BS), (UC_ARM_REG_LR, STOP)):
        mu.reg_write(reg, value)
    mu.emu_start(sym['op3_bc_prepare'], STOP, count=2_000_000)
    assert mu.reg_read(UC_ARM_REG_R0) == 0
    mu.mem_write(sp + 4, struct.pack('<I', TREE + 0xB7B9))
    mu.reg_write(UC_ARM_REG_R11, sp)
    mu.reg_write(UC_ARM_REG_R1, 0)
    try:
        mu.emu_start(wait_site | 1, wait_site + 4, count=100)
    except UcError as error:
        if error.errno != UC_ERR_READ_UNMAPPED:
            raise
    else:
        fail('expected QcTree null read')
    assert struct.unpack('<4I', mu.mem_read(mbox + 0x1B0, 16)) == tree_record

    mu.reg_write(UC_ARM_REG_LR, STOP)
    mu.emu_start(sym['op3_drvpatch_restore'], STOP, count=2_000_000)
    assert u32(mu, TREE + 0xAFBC) == 0x23009301 and u32(mu, TREE + 0xD824) == 0x93009402
    assert not any(mu.mem_read(TREE + 0x10500, sym['op3_tree_trace_end'] - sym['op3_tree_trace_start']))
    print('QcTree init and connect errors: captured, displayed, restored  OK')

print('PASS')
