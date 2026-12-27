"""Read files from an NTFS image, also those Windows stores compressed (WOF, XPRESS Huffman)."""
import mmap
import struct


def fixup(record):
    """NTFS protects every 512 bytes, also on disks with 4096-byte sectors."""
    record = bytearray(record)
    at, count = struct.unpack_from('<HH', record, 4)
    for i in range(1, count):
        assert record[i * 512 - 2:i * 512] == record[at:at + 2], 'damaged NTFS record'
        record[i * 512 - 2:i * 512] = record[at + 2 * i:at + 2 * i + 2]
    return bytes(record)


def attributes(record):
    at = struct.unpack_from('<H', record, 0x14)[0]
    while at + 8 <= len(record):
        kind, length = struct.unpack_from('<II', record, at)
        if kind == 0xFFFFFFFF or not length:
            return
        yield kind, record[at:at + length]
        at += length


def runs(attribute):
    at, cluster = struct.unpack_from('<H', attribute, 0x20)[0], 0
    while at < len(attribute) and attribute[at]:
        n, o = attribute[at] & 15, attribute[at] >> 4
        length = int.from_bytes(attribute[at + 1:at + 1 + n], 'little')
        if o:
            cluster += int.from_bytes(attribute[at + 1 + n:at + 1 + n + o], 'little', signed=True)
        yield (cluster if o else None), length
        at += 1 + n + o


def xpress_huffman(data, size):
    """One chunk of up to 64 KiB ([MS-XCA] 2.2)."""
    lengths = [n for b in data[:256] for n in (b & 15, b >> 4)]
    table, code = [0] * 32768, 0
    for bits in range(1, 16):
        for symbol, length in enumerate(lengths):
            if length == bits:
                span = 1 << (15 - bits)
                table[code:code + span] = [(symbol << 4) | bits] * span
                code += span
    out, at = bytearray(), 260
    word = struct.unpack_from('<HH', data, 256)
    acc, extra = word[0] << 16 | word[1], 16
    while len(out) < size:
        entry = table[acc >> 17]
        symbol, bits = entry >> 4, entry & 15
        acc = acc << bits & 0xFFFFFFFF
        extra -= bits
        if extra < 0:
            acc |= int.from_bytes(data[at:at + 2], 'little') << -extra
            extra += 16
            at += 2
        if symbol < 256:
            out.append(symbol)
            continue
        symbol -= 256
        length, bits = symbol & 15, symbol >> 4
        if length == 15:
            length = data[at]
            at += 1
            if length == 255:
                length = int.from_bytes(data[at:at + 2], 'little')
                at += 2
                assert length >= 15
                length -= 15
            length += 15
        length += 3
        distance = (acc >> (32 - bits) if bits else 0) + (1 << bits)
        acc = acc << bits & 0xFFFFFFFF
        extra -= bits
        if extra < 0:
            acc |= int.from_bytes(data[at:at + 2], 'little') << -extra
            extra += 16
            at += 2
        for _ in range(length):
            out.append(out[-distance])
    assert len(out) == size, 'damaged compressed file'
    return bytes(out)


def unpack_wof(stream, size, chunk):
    count = (size + chunk - 1) // chunk
    base = 4 * (count - 1)
    ends = list(struct.unpack_from('<%dI' % (count - 1), stream)) + [len(stream) - base]
    out, start = [], 0
    for i, end in enumerate(ends):
        part, want = stream[base + start:base + end], min(chunk, size - i * chunk)
        out.append(part if len(part) == want else xpress_huffman(part, want))
        start = end
    return b''.join(out)


class Image:
    def __init__(self, path):
        self.file = open(path, 'rb')
        self.map = mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ)
        boot = self.map[:512]
        assert boot[3:7] == b'NTFS', '%s is not an NTFS image' % path
        self.sector = struct.unpack_from('<H', boot, 11)[0]
        self.cluster = self.sector * boot[13]
        n = struct.unpack_from('<b', boot, 0x40)[0]
        self.size = self.cluster * n if n > 0 else 1 << -n
        at = struct.unpack_from('<Q', boot, 0x30)[0] * self.cluster
        first = fixup(self.map[at:at + self.size])
        self.mft = b''.join(self.map[c * self.cluster:(c + n) * self.cluster]
                            for k, a in attributes(first) if k == 0x80 and a[8] for c, n in runs(a))
        self.names, self.parts = {}, {}
        for i in range(len(self.mft) // self.size):
            r = self.mft[i * self.size:(i + 1) * self.size]
            if r[:4] != b'FILE' or not r[0x16] & 1:
                continue
            r = fixup(r)
            owner = struct.unpack_from('<Q', r, 0x20)[0] & 0xFFFFFFFFFFFF or i
            self.parts.setdefault(owner, []).append(r)
            for kind, a in attributes(r):
                if kind == 0x30:
                    v = a[struct.unpack_from('<H', a, 0x14)[0]:]
                    if v[0x41] != 2:                    # not the 8.3 name
                        name = v[0x42:0x42 + 2 * v[0x40]].decode('utf-16le', 'replace')
                        self.names[struct.unpack_from('<Q', v)[0] & 0xFFFFFFFFFFFF, name.lower()] = owner

    def stream(self, owner, name):
        parts = []
        for r in self.parts[owner]:
            for kind, a in attributes(r):
                at = struct.unpack_from('<H', a, 10)[0]
                if kind == 0x80 and a[at:at + 2 * a[9]].decode('utf-16le') == name:
                    parts.append(a)
        if not parts:
            return None
        if not parts[0][8]:
            n, at = struct.unpack_from('<IH', parts[0], 0x10)
            return parts[0][at:at + n]
        parts.sort(key=lambda a: struct.unpack_from('<Q', a, 0x10)[0])
        size, valid = struct.unpack_from('<QQ', parts[0], 0x30)
        data = b''.join(bytes(n * self.cluster) if c is None else self.map[c * self.cluster:(c + n) * self.cluster]
                        for a in parts for c, n in runs(a))[:size]
        return data[:valid] + bytes(size - min(valid, size))

    def read(self, path):
        owner = 5
        for part in path.replace('/', '\\').strip('\\').split('\\'):
            owner = self.names.get((owner, part.lower()))
            if owner is None:
                raise FileNotFoundError(path)
        packed = self.stream(owner, 'WofCompressedData')
        if packed is None:
            return self.stream(owner, '')
        size = kind = None
        for r in self.parts[owner]:
            for k, a in attributes(r):
                if k == 0xC0:
                    v = a[struct.unpack_from('<H', a, 0x14)[0]:]
                    kind = struct.unpack_from('<I', v, 8 + 12)[0]
                if k == 0x80 and not a[9]:
                    size = struct.unpack_from('<Q', a, 0x30)[0]
        chunk = {0: 4096, 2: 8192, 3: 16384}.get(kind)
        assert chunk, 'compression %r of %s is not supported' % (kind, path)
        return unpack_wof(packed, size, chunk)
