"""Read a file from an NTFS partition on the phone over adb (raw dd), bypassing ntfs-3g.

  python tools/ntfs_raw_read.py <serial> <blockdev> <filename> <out> [--max-bytes N]

Scans $MFT for a record whose $FILE_NAME equals <filename> (case-insensitive) and
dumps its unnamed $DATA (non-resident runlist or resident data).
"""
import struct
import subprocess
import sys


def dd(serial, dev, off, n, bs=4096):
    assert off % bs == 0
    cnt = (n + bs - 1) // bs
    out = subprocess.run(['adb', '-s', serial, 'exec-out',
                          f'dd if={dev} bs={bs} skip={off // bs} count={cnt} 2>/dev/null'],
                         capture_output=True, check=True).stdout
    return out[:n]


def fixup(rec, sector=512):
    sector = 512                        # NTFS protects 512-byte pieces, also on disks with 4096-byte sectors
    uo, uc = struct.unpack_from('<HH', rec, 4)
    usn = rec[uo:uo + 2]
    rec = bytearray(rec)
    for i in range(1, uc):
        end = i * sector - 2
        if end + 2 > len(rec):
            break
        if rec[end:end + 2] != usn:
            return None
        rec[end:end + 2] = rec[uo + 2 * i:uo + 2 * i + 2]
    return bytes(rec)


def attrs(rec):
    off = struct.unpack_from('<H', rec, 0x14)[0]
    while off + 8 <= len(rec):
        t, ln = struct.unpack_from('<II', rec, off)
        if t == 0xFFFFFFFF or ln == 0:
            break
        yield t, rec[off:off + ln]
        off += ln


def runlist(a):
    off = struct.unpack_from('<H', a, 0x20)[0]
    runs, lcn = [], 0
    while off < len(a) and a[off]:      # a full last slot has no terminator
        h = a[off]
        ls, os_ = h & 0xF, h >> 4
        length = int.from_bytes(a[off + 1:off + 1 + ls], 'little')
        delta = int.from_bytes(a[off + 1 + ls:off + 1 + ls + os_], 'little', signed=True) if os_ else None
        off += 1 + ls + os_
        if delta is None:
            runs.append((None, length))
        else:
            lcn += delta
            runs.append((lcn, length))
    return runs


def main():
    serial, dev, name, out = sys.argv[1:5]
    maxb = int(sys.argv[sys.argv.index('--max-bytes') + 1]) if '--max-bytes' in sys.argv else None
    stream = sys.argv[sys.argv.index('--stream') + 1] if '--stream' in sys.argv else ''
    bs = dd(serial, dev, 0, 4096)
    sector = struct.unpack_from('<H', bs, 0x0B)[0]
    spc = bs[0x0D]
    clus = sector * spc
    mft_lcn = struct.unpack_from('<Q', bs, 0x30)[0]
    c = struct.unpack_from('<b', bs, 0x40)[0]
    recsz = clus * c if c > 0 else 1 << (-c)
    print(f'sector={sector} cluster={clus} mft_lcn={mft_lcn} recsz={recsz}')
    rec0 = fixup(dd(serial, dev, mft_lcn * clus, max(recsz, clus))[:recsz], sector)
    mft_runs = None
    for t, a in attrs(rec0):
        if t == 0x80 and a[8]:
            mft_runs = runlist(a)
    print('MFT runs', mft_runs[:8], '...' if len(mft_runs) > 8 else '')
    target = name.lower()
    chunk = 4 << 20
    for lcn, length in mft_runs:
        if lcn is None:
            continue
        base = lcn * clus
        total = length * clus
        for o in range(0, total, chunk):
            buf = dd(serial, dev, base + o, min(chunk, total - o))
            for r in range(0, len(buf) - recsz + 1, recsz):
                raw = buf[r:r + recsz]
                if raw[:4] != b'FILE':
                    continue
                if target.encode('utf-16le') not in raw.lower() and target.encode('utf-16le') not in raw:
                    # quick filter, case-sensitive-ish on utf16
                    low = raw.decode('latin1').lower().encode('latin1')
                    if target.encode('utf-16le') not in low:
                        continue
                rec = fixup(raw, sector)
                if rec is None:
                    continue
                fn = None
                data = None
                for t, a in attrs(rec):
                    if t == 0x30:
                        vo = struct.unpack_from('<H', a, 0x14)[0]
                        nl = a[vo + 0x40]
                        fn = a[vo + 0x42:vo + 0x42 + 2 * nl].decode('utf-16le')
                    if t == 0x80:
                        an = a[struct.unpack_from('<H', a, 0x0A)[0]:][:2 * a[9]].decode('utf-16le')
                        if an == stream:
                            data = a
                    if t == 0xC0 and a[8] == 0:
                        vl, vo = struct.unpack_from('<IH', a, 0x10)
                        print('reparse', a[vo:vo + vl].hex())
                    if t == 0x20:
                        print('note: $ATTRIBUTE_LIST present')
                if not fn or fn.lower() != target or data is None:
                    continue
                print('found record, name', fn)
                if data[8] == 0:
                    vl, vo = struct.unpack_from('<IH', data, 0x10)
                    blob = data[vo:vo + vl]
                else:
                    size = struct.unpack_from('<Q', data, 0x30)[0]
                    runs = runlist(data)
                    print('size', size, 'runs', runs[:10])
                    want = size if maxb is None else min(size, maxb)
                    blob = bytearray()
                    for rl, rn in runs:
                        if len(blob) >= want:
                            break
                        n = min(rn * clus, want - len(blob))
                        blob += bytes(n) if rl is None else dd(serial, dev, rl * clus, n)
                    blob = bytes(blob[:want])
                open(out, 'wb').write(blob)
                print('wrote', len(blob), 'bytes to', out)
                return
    print('not found')


if __name__ == '__main__':
    main()
