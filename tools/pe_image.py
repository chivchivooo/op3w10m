"""Small helper for patching a PE driver in place: address lookup, relocation check, checksum."""
import hashlib
import struct
from pathlib import Path


class PEImage:
    def __init__(self, raw):
        b = self.buf = bytearray(raw)
        self.original = bytes(raw)
        pe = struct.unpack_from("<I", b, 0x3C)[0]
        if b[pe:pe + 4] != b"PE\0\0":
            raise SystemExit("not a PE file")
        count, opt_size = struct.unpack_from("<H", b, pe + 6)[0], struct.unpack_from("<H", b, pe + 20)[0]
        self.opt = pe + 24
        self.base = struct.unpack_from("<I", b, self.opt + 28)[0]
        self.sections = []  # name, rva, virtual size, file offset, raw size, header offset
        for i in range(count):
            h = self.opt + opt_size + i * 40
            vsize, rva, rsize, off = struct.unpack_from("<4I", b, h + 8)
            self.sections.append((bytes(b[h:h + 8]).rstrip(b"\0").decode("latin1"), rva, vsize, off, rsize, h))
        self.relocated = self._relocated_bytes()

    def offset(self, va):
        rva = va - self.base
        for _, start, _, off, rsize, _ in self.sections:
            if start <= rva < start + rsize:
                return off + rva - start
        raise SystemExit(f"address 0x{va:08x} is not in the file")

    def _relocated_bytes(self):
        rva, size = struct.unpack_from("<II", self.buf, self.opt + 96 + 5 * 8)
        out = set()
        pos = self.offset(self.base + rva) if size else 0
        end = pos + size
        while pos < end:
            page, block = struct.unpack_from("<II", self.buf, pos)
            if not block:
                break
            for i in range(8, block, 2):
                entry = struct.unpack_from("<H", self.buf, pos + i)[0]
                kind = entry >> 12
                if kind:
                    va = self.base + page + (entry & 0xFFF)
                    out.update(range(va, va + (4 if kind == 3 else 8)))
            pos += block
        return out

    def read(self, va, size):
        off = self.offset(va)
        return bytes(self.buf[off:off + size])

    def patch(self, va, new, expected=None):
        if expected is not None and self.read(va, len(expected)) != expected:
            raise SystemExit(f"unexpected bytes at 0x{va:08x}: {self.read(va, len(expected)).hex()}")
        if self.relocated.intersection(range(va, va + len(new))):
            raise SystemExit(f"refusing to patch relocated bytes at 0x{va:08x}")
        off = self.offset(va)
        self.buf[off:off + len(new)] = new

    def finish(self):
        """Set the PE checksum and return the file."""
        b, at = self.buf, self.opt + 64
        struct.pack_into("<I", b, at, 0)
        data = bytes(b) + b"\0" * (len(b) & 1)
        total = sum(struct.unpack(f"<{len(data) // 2}H", data))
        while total >> 16:
            total = (total & 0xFFFF) + (total >> 16)
        struct.pack_into("<I", b, at, total + len(b))
        return bytes(b)


def read_checked(path, sha256):
    data = Path(path).read_bytes()
    got = hashlib.sha256(data).hexdigest()
    if got != sha256:
        raise SystemExit(f"{path}: wrong file, SHA-256 {got}, expected {sha256}")
    return data


def write_checked(path, data, sha256):
    got = hashlib.sha256(data).hexdigest()
    if got != sha256:
        raise SystemExit(f"result has SHA-256 {got}, expected {sha256}; nothing written")
    Path(path).write_bytes(data)
    print(f"{path}: {len(data)} bytes, SHA-256 {got}")
