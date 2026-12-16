"""Reproduce the OP3 QUAT_MI2S_RX speaker ACDB from an unmodified HP file.

Offline only. The output is a new file. Select the corresponding QCAUD
TopologySpeaker DeviceID 15 and ChannelAllocation separately on the phone.
"""
import argparse
import hashlib
from pathlib import Path
import struct


SOURCE = "e0fe9e6e560d89c4f870607b577f1659a0e11423594a25866c39692d89c2672b"
EXPECTED = {
    1: "fd3d401246abc4c062605b5b9ace2b1a23b19c92f3815f3ac6fb72dd6d57dbe7",
    2: "80cf3c533cd3ff6882f3978ee475cc90feb901dfbad71d62c15e0dcc2ae1ee41",
}


def build(stock, channels):
    if hashlib.sha256(stock).hexdigest() != SOURCE or channels not in EXPECTED:
        raise ValueError("Expected the stock HP 8996 speaker ACDB and 1 or 2 channels")
    data = bytearray(stock)
    lut = stock.index(b"DPROPLUT")
    pool = stock.index(b"DATAPOOL") + 12
    count, = struct.unpack_from("<I", stock, lut + 12)
    fields = {}
    for pos in range(lut + 16, lut + 16 + 12 * count, 12):
        dev, pid = struct.unpack_from("<II", stock, pos)
        fields[dev, pid] = pos + 8

    def append(pid, *words):
        struct.pack_into("<I", data, fields[15, pid], len(data) - pool)
        data.extend(struct.pack(f"<I{len(words)}I", 4 * len(words), *words))

    # Keep shared HP pool entries intact. Redirect only device 15.
    append(0x113B6, 0x112A7, 0x12A50)
    # v1, no codec, QUAT RX, SD0, mono/stereo, internal WS, bit mask,
    # ADM channel count (+0x1c), zero, 48 kHz mask, RX, linear PCM.
    append(0x113B7, 1, 0, 0x1006, 1, channels - 1, 1, 3, channels, 0, 0x100, 1, 0)
    # ADM_DEVICE_OPEN_V5 uses the low byte of each DWORD in 0x12A4B.
    alias, mapping = (504, [3]) if channels == 1 else (93, [1, 2])
    ref, = struct.unpack_from("<I", stock, fields[alias, 0x12A4B])
    if struct.unpack_from("<9I", stock, pool + ref) != (32, *mapping, *([0] * (8 - channels))):
        raise ValueError("Unexpected HP channel mapping")
    struct.pack_into("<I", data, fields[15, 0x12A4B], ref)
    struct.pack_into("<I", data, pool - 4, len(data) - pool)
    struct.pack_into("<II", data, 24, len(data) - 32, len(data) - 32)
    if hashlib.sha256(data).hexdigest() != EXPECTED[channels]:
        raise ValueError("Output differs from the verified calibration")
    return bytes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--channels", type=int, choices=sorted(EXPECTED), required=True)
    args = parser.parse_args()
    result = build(args.stock.read_bytes(), args.channels)
    with args.output.open("xb") as stream:
        stream.write(result)
    print(hashlib.sha256(result).hexdigest(), args.output)
