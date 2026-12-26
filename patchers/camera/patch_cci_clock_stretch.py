#!/usr/bin/env python3
"""Rear camera focus: let the BU63165 focus chip hold the camera I2C clock.

  python patch_cci_clock_stretch.py <HP qccamplatform8996.sys> <out.sys>

OnePlus runs this chip in the CCI "custom" mode: 400 kHz with qcom,hw-scl-stretch-en = 1. The HP
driver has stretching off for 400 kHz. The last start-up command of the chip then timed out three
times (1 s each) and the chip did not start on every second camera launch.
One byte of the 400 kHz timing row changes; the register value goes from 0x63 to 0x163.
"""
import hashlib
import struct
import sys

import pefile

IN_SHA = "b4971fbb9bf388734825e3832df6c3d673ce8699278df0e874d2616b3c5ffe02"
SITE = 0x004130E8 + 0x96 + 0x0E


def patch(raw: bytes) -> bytes:
    if hashlib.sha256(raw).hexdigest() != IN_SHA:
        raise SystemExit("unexpected input file")
    pe = pefile.PE(data=raw)
    off = pe.get_offset_from_rva(SITE - pe.OPTIONAL_HEADER.ImageBase)
    assert raw[off:off + 3] == b"\x00\x06\x03"
    out = bytearray(raw)
    out[off] = 1
    pe = pefile.PE(data=bytes(out))
    struct.pack_into("<I", out, pe.OPTIONAL_HEADER.get_field_absolute_offset("CheckSum"), pe.generate_checksum())
    assert pefile.PE(data=bytes(out)).verify_checksum()
    return bytes(out)


if __name__ == "__main__":
    result = patch(open(sys.argv[1], "rb").read())
    open(sys.argv[2], "wb").write(result)
    print(hashlib.sha256(result).hexdigest())
