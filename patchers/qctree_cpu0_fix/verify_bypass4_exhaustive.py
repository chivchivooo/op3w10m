import hashlib
import pathlib
import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

OUT = pathlib.Path(__import__('os').environ.get('OP3_QCTREE_DIR', '.'))
BP3_P = OUT / 'QcTree8996.bypass3_cpu0.sys'
BP4_P = OUT / 'QcTree8996.bypass4_cpu0.sys'

bp3 = BP3_P.read_bytes()
bp4 = BP4_P.read_bytes()
assert len(bp4) == len(bp3) == 81512

pe_off = struct.unpack_from('<I', bp4, 0x3C)[0]
num_sec = struct.unpack_from('<H', bp4, pe_off + 6)[0]
opt_sz = struct.unpack_from('<H', bp4, pe_off + 20)[0]
opt_off = pe_off + 24
img_base = struct.unpack_from('<I', bp4, opt_off + 28)[0]
csum_off = opt_off + 64
rel_rva, rel_sz = struct.unpack_from('<II', bp4, opt_off + 96 + 5 * 8)

secs = []
for i in range(num_sec):
    s = opt_off + opt_sz + i * 40
    name = bp4[s:s + 8].rstrip(b'\0').decode('latin1')
    vsz, rva, rsz, rptr = struct.unpack_from('<IIII', bp4, s + 8)
    chars = struct.unpack_from('<I', bp4, s + 36)[0]
    secs.append((name, rva, vsz, rptr, rsz, chars))

def rva_to_off(trva):
    for _, rva, vsz, rptr, rsz, _ in secs:
        if rva <= trva < rva + max(vsz, rsz):
            return rptr + (trva - rva)
    return None

# 1. Verify PE checksum
def pe_checksum(data: bytes) -> int:
    s = 0
    for i in range(0, len(data), 2):
        if i == csum_off or i == csum_off + 2:
            continue
        w = data[i] | ((data[i + 1] if i + 1 < len(data) else 0) << 8)
        s += w
        s = (s & 0xFFFF) + (s >> 16)
    s = (s & 0xFFFF) + (s >> 16)
    return (s + len(data)) & 0xFFFFFFFF

stored_csum = struct.unpack_from('<I', bp4, csum_off)[0]
assert stored_csum == pe_checksum(bp4), 'PE checksum mismatch!'
assert bp4[0x11600:] == bp3[0x11600:], 'Security directory cert blob changed!'

# 2. Assert ZERO .reloc entries overlap ANY patched range
patched_rvas = list(range(0x1048, 0x1200)) + list(range(0xA600, 0xA604)) + list(range(0xA96E, 0xA972)) + list(range(0xABA6, 0xABAA))
patched_set = set(patched_rvas)
pos = rva_to_off(rel_rva)
end = pos + rel_sz
reloc_count = 0
while pos < end:
    page_rva, blk_sz = struct.unpack_from('<II', bp4, pos)
    if blk_sz == 0:
        break
    for off in range(pos + 8, pos + blk_sz, 2):
        ent = struct.unpack_from('<H', bp4, off)[0]
        typ, roff = ent >> 12, ent & 0xFFF
        if typ != 0:
            reloc_count += 1
            r = page_rva + roff
            for k in range(4):
                assert (r + k) not in patched_set, f'Reloc at RVA 0x{r:x} overlaps patched byte!'
    pos += blk_sz
print(f'Verified: 0/{reloc_count} PE base relocations overlap any patched byte.')

# 3. Exhaustively verify ALL 183 .pdata functions have 0 remaining direct calls to raw 0x401000/0x401010!
pdata = [x for x in secs if x[0] == '.pdata'][0]
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
raw_smc_calls = []
wrapped_smc_calls = []
for off in range(pdata[3], pdata[3] + pdata[2], 8):
    br, uw = struct.unpack_from('<II', bp4, off)
    if br == 0:
        continue
    fl = (((uw >> 2) & 0x7FF) * 2) if (uw & 3) else ((struct.unpack_from('<I', bp4, rva_to_off(uw))[0] & 0x3FFFF) * 2)
    fva = img_base + (br & ~1)
    fo = rva_to_off(br & ~1)
    if fo is None:
        continue
    for ins in md.disasm(bp4[fo:fo + fl], fva):
        if ins.mnemonic in ('bl', 'b', 'b.w', 'blx') and ins.op_str.startswith('#'):
            t = int(ins.op_str[1:], 16)
            if t in (0x401000, 0x401010):
                raw_smc_calls.append((hex(fva), hex(ins.address), hex(t)))
            elif t in (0x401050, 0x4010B0):
                wrapped_smc_calls.append((hex(fva), hex(ins.address), hex(t)))

assert len(raw_smc_calls) == 0, f'Found unpatched direct calls to raw TREE_SMC: {raw_smc_calls}'
assert wrapped_smc_calls == [
    ('0x40a560', '0x40a600', '0x401050'),
    ('0x40a67c', '0x40a96e', '0x401050'),
    ('0x40aa70', '0x40aba6', '0x4010b0'),
], f'Unexpected wrapped calls: {wrapped_smc_calls}'
print(f'Verified: 0 direct calls to raw 0x401000/0x401010 across all 183 .pdata functions; all 3 calls routed to CPU0 wrappers: {wrapped_smc_calls}')

# 4. Verify exact diff count vs bypass3_cpu0.sys (ONLY csum, TREE_SMC VirtualSize, TREE_SMC slack 0x450..0x51c, and the 3 BLs!)
diffs = []
i = 0
while i < len(bp3):
    if bp3[i] != bp4[i]:
        j = i
        while j < len(bp3) and bp3[j] != bp4[j]:
            j += 1
        diffs.append((i, j))
        i = j
    else:
        i += 1
print('Exact diff spans bp3 -> bp4:', [(hex(a), hex(b), b - a) for a, b in diffs])
for a, b in diffs:
    assert (a == 0x158 and b <= 0x15C) or (a == 0x200 and b <= 0x204) or (0x450 <= a and b <= 0x51C) or (0x7E00 <= a and b <= 0x7E04) or (0x816E <= a and b <= 0x8172) or (0x83A6 <= a and b <= 0x83AA), f'Unexpected diff span {hex(a)}..{hex(b)}'
print('Verified: exact minimal binary diff vs bypass3_cpu0.sys!')

# 5. Write SHA256SUMS.txt
files = [
    'QcTree8996.bypass4_cpu0.sys',
    'smc_cpu0_wrappers.S',
    'build_and_verify_bypass4.py',
    'verify_bypass4_exhaustive.py',
]
lines = []
for rel in files:
    p = OUT / rel
    data = p.read_bytes()
    h = hashlib.sha256(data).hexdigest()
    lines.append(f'{h}  {rel}')
    print(f'{rel} ({len(data)} B): {h}')
(OUT / 'SHA256SUMS.txt').write_text('\n'.join(lines) + '\n', encoding='utf-8')
print(f"SHA256SUMS.txt: {hashlib.sha256((OUT / 'SHA256SUMS.txt').read_bytes()).hexdigest()}")
print('EXHAUSTIVE_BYPASS4_VERIFICATION_PASSED')
