"""Read-only: print values of a key in an offline hive.
Usage: python tools/hive_dump.py <hive> <key\\path> [--recurse]
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'w10m/liveboot/w10m-alioth-liveboot/tools'))
from hivedit import Hive  # noqa: E402


def values(h, nk):
    out = []
    n = h.u32(nk, 0x24)
    if not n:
        return out
    lst = h.u32(nk, 0x28)
    for i in range(n):
        v = h.u32(lst, 4 * i)
        c = h.cell(v)
        name = bytes(h.d[c + 0x14:c + 0x14 + h.u16(v, 2)]).decode('latin-1')
        size, doff, typ = h.u32(v, 4), h.u32(v, 8), h.u32(v, 0xC)
        if size & 0x80000000:
            data = struct.pack('<I', doff)[:size & 0x7FFFFFFF]
        else:
            data = bytes(h.d[h.cell(doff):h.cell(doff) + size])
        if typ == 4 and len(data) == 4:
            s = '0x%08X (%d)' % (struct.unpack('<I', data)[0], struct.unpack('<i', data)[0])
        elif typ in (1, 2):
            s = data.decode('utf-16le', 'replace').rstrip('\0')
        elif typ == 7:
            s = ' | '.join(x for x in data.decode('utf-16le', 'replace').split('\0') if x)
        else:
            s = data[:64].hex()
        out.append((name or '(default)', typ, s))
    return out


def walk(h, nk, path, recurse):
    print('[%s]' % path)
    for name, typ, s in values(h, nk):
        print('  %s (%d) = %s' % (name, typ, s))
    if recurse:
        for sk in h.subkeys(nk):
            walk(h, sk, path + '\\' + h.name(sk), recurse)


def main():
    h = Hive(sys.argv[1])
    nk = h.root
    for part in sys.argv[2].split('\\'):
        if not part:
            continue
        nk = h.child(nk, part)
        if nk is None:
            raise SystemExit('missing key part: ' + part)
    walk(h, nk, sys.argv[2], '--recurse' in sys.argv)


if __name__ == '__main__':
    main()
