"""Replay new-format (Windows 8.1+) registry transaction logs (HvLE) into a base hive.

Usage:
  python tools/hive_replay.py <hive> <out> [--info]

Reads <hive>.LOG1 and <hive>.LOG2 next to <hive>. Log entries whose sequence number
is at or above the base block's secondary sequence number are applied in order while
they are consecutive and their Marvin32 hashes verify. The result has equal sequence
numbers, the last entry's hive-bins size, a recomputed base block checksum, and a file
length of 0x1000 + hive-bins size.
"""
import struct
import sys
from pathlib import Path

M32 = 0xFFFFFFFF
SEED = 0x82EF4D887A4E55C5


def _rotl(x, n):
    return ((x << n) | (x >> (32 - n))) & M32


def marvin32(data, seed=SEED):
    s0, s1 = seed & M32, seed >> 32

    def mix(s0, s1):
        s1 ^= s0
        s0 = _rotl(s0, 20)
        s0 = (s0 + s1) & M32
        s1 = _rotl(s1, 9)
        s1 ^= s0
        s0 = _rotl(s0, 27)
        s0 = (s0 + s1) & M32
        s1 = _rotl(s1, 19)
        return s0, s1

    n = len(data) // 4
    for (w,) in struct.iter_unpack('<I', data[:n * 4]):
        s0 = (s0 + w) & M32
        s0, s1 = mix(s0, s1)
    tail = data[n * 4:]
    final = 0x80
    for i, b in enumerate(tail):
        final |= b << (8 * i)
    final = (0x80 << (8 * len(tail))) | int.from_bytes(tail, 'little') if tail else 0x80
    s0 = (s0 + final) & M32
    s0, s1 = mix(s0, s1)
    s0, s1 = mix(s0, s1)
    return (s1 << 32) | s0


def entries(log):
    off = 0x200
    while off + 0x28 <= len(log) and log[off:off + 4] == b'HvLE':
        size, flags, seq, bins, count = struct.unpack_from('<5I', log, off + 4)
        h1, h2 = struct.unpack_from('<QQ', log, off + 0x18)
        if size < 0x28 or off + size > len(log) or size % 512:
            break
        body = log[off:off + size]
        ok = marvin32(body[0x28:]) == h1 and marvin32(body[:0x20]) == h2
        descs = [struct.unpack_from('<II', body, 0x28 + 8 * i) for i in range(count)]
        yield dict(seq=seq, bins=bins, flags=flags, ok=ok, body=body, descs=descs, at=off)
        off += size


def checksum(base):
    x = 0
    for (w,) in struct.iter_unpack('<I', base[:0x1FC]):
        x ^= w
    return 1 if x == 0 else 0xFFFFFFFE if x == M32 else x


def main():
    hive_path, out_path = Path(sys.argv[1]), Path(sys.argv[2])
    info = '--info' in sys.argv
    hive = bytearray(hive_path.read_bytes())
    assert hive[:4] == b'regf'
    seq1, seq2 = struct.unpack_from('<II', hive, 4)
    bins_size = struct.unpack_from('<I', hive, 0x28)[0]
    print(f'base: seq1={seq1} seq2={seq2} bins=0x{bins_size:x} len=0x{len(hive):x} '
          f'cksum_ok={checksum(hive) == struct.unpack_from("<I", hive, 0x1FC)[0]}')
    found = {}
    for suffix in ('.LOG1', '.LOG2'):
        p = hive_path.with_name(hive_path.name + suffix)
        if not p.exists() or p.stat().st_size < 0x200:
            continue
        log = p.read_bytes()
        n = 0
        for e in entries(log):
            n += 1
            if info:
                print(f'  {suffix} seq={e["seq"]} ok={e["ok"]} pages={len(e["descs"])} bins=0x{e["bins"]:x}')
            if e['ok'] and (e['seq'] not in found):
                found[e['seq']] = e
        print(f'{suffix}: {n} entries, valid seqs {min((s for s in found), default=None)}..{max(found, default=None)}')
    want = seq2
    applied = []
    while want in found:
        e = found[want]
        body = e['body']
        data = 0x28 + 8 * len(e['descs'])
        need = 0x1000 + e['bins']
        if len(hive) < need:
            hive.extend(bytes(need - len(hive)))
        for poff, plen in e['descs']:
            hive[0x1000 + poff:0x1000 + poff + plen] = body[data:data + plen]
            data += plen
        bins_size = e['bins']
        applied.append(want)
        want += 1
    if not applied and seq1 != seq2:
        later = sorted(s for s in found if s > seq2)
        if '--accept-base' not in sys.argv or later:
            raise SystemExit(f'dirty hive but no entry with seq {seq2}; later entries: {later[:5]} '
                             '(empty logs after a crash: rerun with --accept-base, then walk the hive)')
        print('accepting dirty base with empty logs (--accept-base)')
    final_seq = (applied[-1] + 1) if applied else seq1
    struct.pack_into('<II', hive, 4, final_seq, final_seq)
    struct.pack_into('<I', hive, 0x28, bins_size)
    del hive[0x1000 + bins_size:]
    struct.pack_into('<I', hive, 0x1FC, checksum(hive))
    # every hive bin must chain to the end
    off = 0
    while off < bins_size:
        assert hive[0x1000 + off:0x1000 + off + 4] == b'hbin', hex(off)
        assert struct.unpack_from('<I', hive, 0x1000 + off + 4)[0] == off, hex(off)
        off += struct.unpack_from('<I', hive, 0x1000 + off + 8)[0]
    assert off == bins_size
    out_path.write_bytes(hive)
    print(f'applied {len(applied)} entries {applied[:1]}..{applied[-1:]}; seq={final_seq} '
          f'bins=0x{bins_size:x} len=0x{len(hive):x} -> {out_path}')


if __name__ == '__main__':
    main()
