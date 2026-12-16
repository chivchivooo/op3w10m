"""Patch words in a PE at RVAs (with expected old values) and fix the PE checksum.
python tools/pe_patch.py <in> <out> <rva>:<old_hex>:<new_hex> [...]"""
import struct, sys
b = bytearray(open(sys.argv[1], 'rb').read())
pe, = struct.unpack_from('<I', b, 0x3C)
n, = struct.unpack_from('<H', b, pe + 6); osz, = struct.unpack_from('<H', b, pe + 20)
secs = [struct.unpack_from('<8sIIII', b, pe + 24 + osz + i * 40) for i in range(n)]
def r2o(r):
    for nm, vs, va, rs, ro in secs:
        if va <= r < va + rs: return r - va + ro
    raise SystemExit('rva %x not in file' % r)
for spec in sys.argv[3:]:
    rva, old, new = (int(x, 16) for x in spec.split(':'))
    o = r2o(rva)
    cur, = struct.unpack_from('<I', b, o)
    if cur != old: raise SystemExit('rva %x: %08x != expected %08x' % (rva, cur, old))
    struct.pack_into('<I', b, o, new)
    print('rva %x: %08x -> %08x' % (rva, old, new))
co = pe + 24 + 64
struct.pack_into('<I', b, co, 0)
s = 0
for i in range(0, len(b) - 1, 2):
    s += b[i] | (b[i + 1] << 8); s = (s & 0xFFFF) + (s >> 16)
if len(b) & 1: s += b[-1]; s = (s & 0xFFFF) + (s >> 16)
s = (s & 0xFFFF) + (s >> 16)
struct.pack_into('<I', b, co, s + len(b))
open(sys.argv[2], 'wb').write(b)
print('checksum %08x' % (s + len(b)))
