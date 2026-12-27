"""Take partitions out of a Windows Phone FFU image (store version 1)."""
import struct


class Ffu:
    def __init__(self, path):
        f = self.file = open(path, 'rb')

        def up(n):
            return (n + chunk - 1) // chunk * chunk

        size, sign, chunk, _, catalog, hashes = struct.unpack('<I12sIIII', f.read(32))
        assert sign == b'SignedImage ', '%s is not an FFU image' % path
        chunk *= 1024
        at = up(size + catalog + hashes)
        f.seek(at)
        size, sign, manifest = struct.unpack('<I12sI', f.read(20))
        assert sign == b'ImageFlash  '
        at = up(at + size + manifest)
        f.seek(at)
        head = f.read(248)
        assert struct.unpack_from('<H', head, 4)[0] == 1, 'FFU version 2 is not supported'
        self.block, count, length, _, checks = struct.unpack_from('<5I', head, 204)
        f.seek(at + 248 + checks)
        table, p, n, self.map = f.read(length), 0, 0, {}
        for _ in range(count):
            places, blocks = struct.unpack_from('<II', table, p)
            p += 8
            for _ in range(places):
                method, first = struct.unpack_from('<II', table, p)
                p += 8
                if method == 0:
                    self.map.update((first + k, n + k) for k in range(blocks))
            n += blocks
        self.start = up(at + 248 + checks + length)
        gpt = self.read(512, 512)
        assert gpt[:8] == b'EFI PART'
        first, count, size = struct.unpack_from('<QII', gpt, 72)
        entries = self.read(first * 512, count * size)
        self.parts = {}
        for i in range(0, count * size, size):
            a, b = struct.unpack_from('<QQ', entries, i + 32)
            if a:
                self.parts[entries[i + 56:i + 128].decode('utf-16le').rstrip('\0')] = a * 512, (b - a + 1) * 512

    def data(self, number):
        if number not in self.map:
            return None
        self.file.seek(self.start + self.map[number] * self.block)
        return self.file.read(self.block)

    def read(self, at, length):
        out = b''.join(self.data(n) or bytes(self.block) for n in range(at // self.block, (at + length - 1) // self.block + 1))
        return out[at % self.block:][:length]

    def extract(self, name, target):
        """Parts that are empty in the FFU take no space in the target file."""
        at, length = self.parts[name]
        with open(target, 'wb') as out:
            for n in range(at // self.block, (at + length - 1) // self.block + 1):
                block = self.data(n)
                if block:
                    a, b = max(at, n * self.block), min(at + length, (n + 1) * self.block)
                    out.seek(a - at)
                    out.write(block[a - n * self.block:b - n * self.block])
            out.truncate(length)
