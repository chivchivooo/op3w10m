"""Small offline registry editor: set values and add keys. The original cells stay valid.

The hive grows by a block when it needs room. With grow=False new cells go into unused room, the size stays the same.
"""
import struct
import time

BASE, NONE = 0x1000, 0xFFFFFFFF
SZ, EXPAND, BINARY, DWORD, MULTI = 1, 2, 3, 4, 7


def encode(kind, value):
    if isinstance(value, bytes):
        return value
    if kind == DWORD:
        return struct.pack('<I', value)
    if kind in (SZ, EXPAND):
        return (value + '\0').encode('utf-16le')
    if kind == MULTI:
        return (''.join(v + '\0' for v in value) + '\0').encode('utf-16le')
    return bytes(value)                 # BINARY and everything already encoded


class Hive:
    def __init__(self, data, grow=True):
        self.d = bytearray(data)
        assert self.d[:4] == b'regf' and self.d[4:8] == self.d[8:12], 'not a clean registry hive'
        self.root, self.size = struct.unpack_from('<II', self.d, 0x24)
        del self.d[BASE + self.size:]
        self.now = (int(time.time()) + 11644473600) * 10000000
        self.free = None                                    # position and size of unused room in the last new block
        self.unused = None if grow else self.gaps()

    def gaps(self):
        """[(size, cell)] of the unused cells"""
        out, block = [], 0
        while block < self.size:
            mark, _, length = struct.unpack_from('<4sII', self.d, BASE + block)
            assert mark == b'hbin' and length and not length & 0xFFF, 'damaged registry hive'
            cell = block + 0x20
            while cell < block + length:
                size = struct.unpack_from('<i', self.d, BASE + cell)[0]
                assert size and not size & 7 and cell + abs(size) <= block + length, 'damaged registry hive'
                if size > 0:
                    out.append((size, cell))
                cell += abs(size)
            block += length
        return sorted(out)

    # cells: offsets count from the first block, the 4 bytes in front of the data are the (negative) size
    def get(self, cell, at, form='<I'):
        return struct.unpack_from(form, self.d, BASE + cell + 4 + at)[0]

    def put(self, cell, at, value, form='<I'):
        struct.pack_into(form, self.d, BASE + cell + 4 + at, value)

    def room(self, cell):
        return -struct.unpack_from('<i', self.d, BASE + cell)[0] - 4

    def bytes(self, cell, at, length):
        return bytes(self.d[BASE + cell + 4 + at:BASE + cell + 4 + at + length])

    def new(self, data):
        need = max(16, len(data) + 4 + 7 & ~7)
        if self.unused is not None:
            fits = next((gap for gap in self.unused if gap[0] >= need), None)
            assert fits, 'no unused room left in the registry hive'
            self.unused.remove(fits)
            self.free = [fits[1], fits[0]]
        if self.free is None or self.free[1] < need:
            block = max(0x1000, need + 0x20 + 0xFFF & ~0xFFF)
            self.d += struct.pack('<4sIIQQI', b'hbin', self.size, block, 0, self.now, 0) + bytes(block - 0x20)
            self.free = [self.size + 0x20, block - 0x20]
            self.size += block
            struct.pack_into('<i', self.d, BASE + self.free[0], self.free[1])
        cell, left = self.free[0], self.free[1] - need
        if left < 16:
            need, left = need + left, 0
        struct.pack_into('<i', self.d, BASE + cell, -need)
        self.d[BASE + cell + 4:BASE + cell + need] = data.ljust(need - 4, b'\0')
        self.free = [cell + need, left] if left else None
        if left:
            struct.pack_into('<i', self.d, BASE + cell + need, left)
        if self.unused is not None and left:
            self.unused = sorted(self.unused + [(left, cell + need)])
        return cell

    def key_name(self, key):
        raw = self.bytes(key, 0x4C, self.get(key, 0x48, '<H'))
        return raw.decode('latin-1' if self.get(key, 2, '<H') & 0x20 else 'utf-16le')

    def leaves(self, key):
        """[(leaf cell, [keys])] and the index cell above them, if any"""
        if not self.get(key, 0x14):
            return [], None
        top = self.get(key, 0x1C)
        kind = self.bytes(top, 0, 2)
        cells = [self.get(top, 4 + 4 * i) for i in range(self.get(top, 2, '<H'))] if kind == b'ri' else [top]
        out = []
        for leaf in cells:
            step = 4 if self.bytes(leaf, 0, 2) == b'li' else 8
            out.append((leaf, [self.get(leaf, 4 + step * i) for i in range(self.get(leaf, 2, '<H'))]))
        return out, top if kind == b'ri' else None

    def child(self, key, name):
        for _, keys in self.leaves(key)[0]:
            for k in keys:
                if self.key_name(k).upper() == name.upper():
                    return k
        return None

    def add_key(self, parent, name):
        raw = name.encode('latin-1')
        security = self.get(parent, 0x2C)
        self.put(security, 0x0C, self.get(security, 0x0C) + 1)          # one more user of the same access rules
        key = self.new(struct.pack('<2sHQIIIIIIIIIIIIIIIHH', b'nk', 0x20, self.now, 0, parent, 0, 0, NONE, NONE, 0, NONE,
                                   security, NONE, 0, 0, 0, 0, 0, len(raw), 0) + raw)
        leaves, index = self.leaves(parent)
        number = 0
        for number, (_, keys) in enumerate(leaves):
            if self.key_name(keys[-1]).upper() > name.upper():
                break
        keys = leaves[number][1] if leaves else []
        keys = sorted(keys + [key], key=lambda k: self.key_name(k).upper())
        entries = b''
        for k in keys:
            h = 0
            for c in self.key_name(k).upper():
                h = h * 37 + ord(c) & 0xFFFFFFFF
            entries += struct.pack('<II', k, h)
        leaf = self.new(struct.pack('<2sH', b'lh', len(keys)) + entries)
        if index is None:
            self.put(parent, 0x1C, leaf)
        else:
            self.put(index, 4 + 4 * number, leaf)
        self.put(parent, 0x14, self.get(parent, 0x14) + 1)
        self.put(parent, 0x34, max(self.get(parent, 0x34), 2 * len(name)))
        return key

    def key(self, path, create=False):
        at = self.root
        for part in path.split('\\'):
            found = self.child(at, part)
            if found is None:
                if not create:
                    raise KeyError(path)
                found = self.add_key(at, part)
            at = found
        return at

    def keys(self, path):
        return [self.key_name(k) for _, keys in self.leaves(self.key(path))[0] for k in keys]

    def remove(self, path, name):
        try:
            key = self.key(path)
        except KeyError:
            return
        for i, (found, _, _) in enumerate(self.values(path)):
            if found.upper() == name.upper():
                table, count = self.get(key, 0x28), self.get(key, 0x24) - 1
                self.put(table, 4 * i, self.get(table, 4 * count))
                self.put(key, 0x24, count)
                return

    def values(self, path):
        """[(name, type, data)] of a key"""
        key, out = self.key(path), []
        for i in range(self.get(key, 0x24)):
            v = self.get(self.get(key, 0x28), 4 * i)
            name = self.bytes(v, 0x14, self.get(v, 2, '<H')).decode('latin-1' if self.get(v, 0x10, '<H') & 1 else 'utf-16le')
            size = self.get(v, 4)
            data = self.bytes(v, 8, size & 7) if size & 0x80000000 else self.bytes(self.get(v, 8), 0, size)
            out.append((name, self.get(v, 12), data))
        return out

    def set(self, path, name, kind, value, create=True):
        key, data = self.key(path, create), encode(kind, value)
        count, table = self.get(key, 0x24), self.get(key, 0x28)
        for i in range(count):
            v = self.get(table, 4 * i)
            text = self.bytes(v, 0x14, self.get(v, 2, '<H')).decode('latin-1' if self.get(v, 0x10, '<H') & 1 else 'utf-16le')
            if text.upper() == name.upper():
                break
        else:
            raw = name.encode('latin-1')
            v = self.new(struct.pack('<2sHIIIHH', b'vk', len(raw), 0x80000000, 0, kind, 1 if raw else 0, 0) + raw)
            old = self.bytes(table, 0, 4 * count) if count else b''
            self.put(key, 0x28, self.new(old + struct.pack('<I', v)))
            self.put(key, 0x24, count + 1)
            self.put(key, 0x3C, max(self.get(key, 0x3C), 2 * len(name)))
        assert len(data) <= 16344
        size, cell = self.get(v, 4), self.get(v, 8)
        if len(data) <= 4:
            self.put(v, 8, int.from_bytes(data, 'little'))
            self.put(v, 4, 0x80000000 | len(data))
        else:
            if size & 0x80000000 or not size or self.room(cell) < len(data):
                self.put(v, 8, self.new(data))
            else:
                at = BASE + cell + 4
                self.d[at:at + self.room(cell)] = data.ljust(self.room(cell), b'\0')
            self.put(v, 4, len(data))
        self.put(v, 12, kind)
        self.put(key, 0x40, max(self.get(key, 0x40), len(data)))

    def data(self):
        struct.pack_into('<I', self.d, 0x28, self.size)
        struct.pack_into('<II', self.d, 4, *[struct.unpack_from('<I', self.d, 4)[0] + 1] * 2)
        check = 0
        for word in struct.unpack_from('<127I', self.d):
            check ^= word
        struct.pack_into('<I', self.d, 0x1FC, {0: 1, NONE: NONE - 1}.get(check, check))
        return bytes(self.d)
