"""Extract files (WOF-compressed or plain) from an NTFS partition on the phone over adb.

  python tools/ntfs_wof_extract.py <serial> <blockdev> <outdir> <name> [<name> ...]

The $MFT is read once (cached as <outdir>/.mft-<dev>.bin). For each name (case-insensitive,
first match of a record whose $FILE_NAME equals it) the unnamed $DATA is written; when the
file carries a WOF reparse point (tag 0x80000017) its WofCompressedData stream is
decompressed with ntdll (XPRESS4K/8K/16K) or reported (LZX is not supported).
"""
import ctypes
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ntfs_raw_read import dd, fixup, attrs, runlist  # noqa: E402


def xpress_chunks(data, size, chunk):
    ntdll = ctypes.WinDLL('ntdll')
    n = (size + chunk - 1) // chunk
    table = [0] + list(struct.unpack_from('<%dI' % (n - 1), data, 0))
    base = 4 * (n - 1)
    ends = table[1:] + [len(data) - base]
    ws_size, frag = ctypes.c_ulong(0), ctypes.c_ulong(0)
    ntdll.RtlGetCompressionWorkSpaceSize(4, ctypes.byref(ws_size), ctypes.byref(frag))
    ws = ctypes.create_string_buffer(max(ws_size.value, 1))
    out = bytearray()
    for i in range(n):
        usize = min(chunk, size - i * chunk)
        comp = data[base + table[i]:base + ends[i]]
        if len(comp) == usize:
            out += comp
            continue
        buf = ctypes.create_string_buffer(usize)
        final = ctypes.c_ulong(0)
        st = ntdll.RtlDecompressBufferEx(4, buf, usize, comp, len(comp), ctypes.byref(final), ws)
        if st != 0 or final.value != usize:
            raise RuntimeError('chunk %d: status 0x%x' % (i, st & 0xFFFFFFFF))
        out += buf.raw
    return bytes(out)


def read_attr_data(serial, dev, clus, a):
    if a[8] == 0:
        vl, vo = struct.unpack_from('<IH', a, 0x10)
        return a[vo:vo + vl], vl
    size = struct.unpack_from('<Q', a, 0x30)[0]
    blob = bytearray()
    for lcn, n in runlist(a):
        if len(blob) >= size:
            break
        take = min(n * clus, size - len(blob))
        blob += bytes(take) if lcn is None else dd(serial, dev, lcn * clus, take)
    return bytes(blob[:size]), size


def main():
    serial, dev, outdir = sys.argv[1:4]
    names = [n.lower() for n in sys.argv[4:]]
    out = Path(outdir)
    out.mkdir(parents=True, exist_ok=True)
    bs = dd(serial, dev, 0, 4096)
    sector = struct.unpack_from('<H', bs, 0x0B)[0]
    clus = sector * bs[0x0D]
    mft_lcn = struct.unpack_from('<Q', bs, 0x30)[0]
    c = struct.unpack_from('<b', bs, 0x40)[0]
    recsz = clus * c if c > 0 else 1 << (-c)
    cache = out / ('.mft-%s.bin' % dev.replace('/', '_'))
    if not cache.exists():
        rec0 = fixup(dd(serial, dev, mft_lcn * clus, max(recsz, clus))[:recsz], sector)
        mft = bytearray()
        for t, a in attrs(rec0):
            if t == 0x80 and a[8] and a[9] == 0:
                for lcn, n in runlist(a):
                    for o in range(0, n * clus, 8 << 20):
                        mft += dd(serial, dev, lcn * clus + o, min(8 << 20, n * clus - o))
        cache.write_bytes(mft)
    mft = cache.read_bytes()
    want = set(names)
    for r in range(0, len(mft) - recsz + 1, recsz):
        if not want:
            break
        raw = mft[r:r + recsz]
        if raw[:4] != b'FILE':
            continue
        rec = fixup(raw, sector)
        if rec is None:
            continue
        fn, data, wof, reparse = None, None, None, None
        for t, a in attrs(rec):
            if t == 0x30:
                vo = struct.unpack_from('<H', a, 0x14)[0]
                nl = a[vo + 0x40]
                if a[vo + 0x41] != 2:          # skip DOS 8.3 names
                    fn = a[vo + 0x42:vo + 0x42 + 2 * nl].decode('utf-16le')
            elif t == 0x80:
                an = a[struct.unpack_from('<H', a, 0x0A)[0]:][:2 * a[9]].decode('utf-16le')
                if an == '':
                    data = a
                elif an == 'WofCompressedData':
                    wof = a
            elif t == 0xC0 and a[8] == 0:
                vl, vo = struct.unpack_from('<IH', a, 0x10)
                reparse = a[vo:vo + vl]
        if not fn or fn.lower() not in want:
            continue
        dst = out / fn
        if reparse and struct.unpack_from('<I', reparse)[0] == 0x80000017 and wof is not None:
            size = struct.unpack_from('<Q', data, 0x30)[0] if data is not None and data[8] else 0
            alg = struct.unpack_from('<I', reparse, 20)[0]
            chunk = {0: 4096, 1: 32768, 2: 8192, 3: 16384}[alg]
            if alg == 1:
                print(fn, 'LZX not supported')
                want.discard(fn.lower())
                continue
            comp, _ = read_attr_data(serial, dev, clus, wof)
            blob = xpress_chunks(comp, size, chunk)
        elif data is not None:
            blob, _ = read_attr_data(serial, dev, clus, data)
        else:
            print(fn, 'no data (attribute list?)')
            continue
        dst.write_bytes(blob)
        print('%-28s %9d bytes  %s' % (fn, len(blob), 'MZ' if blob[:2] == b'MZ' else 'not PE'))
        want.discard(fn.lower())
    for n in want:
        print(n, 'not found')


if __name__ == '__main__':
    main()
