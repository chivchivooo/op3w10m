"""Decompress a raw WofCompressedData stream (XPRESS4K/8K/16K) with ntdll.
Usage: python tools/wof_decompress.py <stream> <uncompressed_size> <out> [chunk=4096]
"""
import ctypes
import struct
import sys

ntdll = ctypes.WinDLL('ntdll')
COMPRESSION_FORMAT_XPRESS_HUFF = 4


def decompress_chunk(comp, size):
    out = ctypes.create_string_buffer(size)
    final = ctypes.c_ulong(0)
    ws_size, frag = ctypes.c_ulong(0), ctypes.c_ulong(0)
    ntdll.RtlGetCompressionWorkSpaceSize(COMPRESSION_FORMAT_XPRESS_HUFF, ctypes.byref(ws_size), ctypes.byref(frag))
    ws = ctypes.create_string_buffer(max(ws_size.value, 1))
    st = ntdll.RtlDecompressBufferEx(COMPRESSION_FORMAT_XPRESS_HUFF, out, size, comp, len(comp),
                                     ctypes.byref(final), ws)
    if st != 0 or final.value != size:
        raise SystemExit('chunk decompress failed st=0x%x got=%d want=%d' % (st & 0xFFFFFFFF, final.value, size))
    return out.raw


def main():
    data = open(sys.argv[1], 'rb').read()
    size = int(sys.argv[2], 0)
    chunk = int(sys.argv[4], 0) if len(sys.argv) > 4 else 4096
    n = (size + chunk - 1) // chunk
    table = [0] + list(struct.unpack_from('<%dI' % (n - 1), data, 0))
    base = 4 * (n - 1)
    ends = table[1:] + [len(data) - base]
    out = bytearray()
    for i in range(n):
        usize = min(chunk, size - i * chunk)
        comp = data[base + table[i]:base + ends[i]]
        out += comp if len(comp) == usize else decompress_chunk(comp, usize)
    open(sys.argv[3], 'wb').write(out)
    print('wrote', len(out))


if __name__ == '__main__':
    main()
