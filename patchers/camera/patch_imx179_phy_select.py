#!/usr/bin/env python3
"""Front camera (IMX179): connect the CSI decoder to the right receiver.

  python patch_imx179_phy_select.py <driver from patch_imx179_id_mask.py> <out.sys>

The HP driver uses one number for both the CSID (decoder) and the CSIPHY (receiver): its front
camera is on CSID2 + CSIPHY2. On the OnePlus 3 it is CSID1 + CSIPHY2, so the driver wrote
CSID_CORE_CTRL_1 = 0x3000F (PHY_SEL = 1), listened to an empty input and gave up after two
seconds without a frame (0xE801000C). Two NOPs keep PHY_SEL at 2: 0x5000F.
"""
import hashlib
import struct
import sys

import pefile

IN_SHA = "817c8b212f4853c13abcdc70726d0d3227f31c2040ec06729dc8de6a634c712f"
SITE = 0x004045EA                       # it lt; movlt sl, sb   (sl is already 2)
OLD, NEW = bytes.fromhex("b8bfca46"), bytes.fromhex("00bf00bf")


def patch(raw: bytes) -> bytes:
    if hashlib.sha256(raw).hexdigest() != IN_SHA:
        raise SystemExit("unexpected input file")
    pe = pefile.PE(data=raw)
    off = pe.get_offset_from_rva(SITE - pe.OPTIONAL_HEADER.ImageBase)
    assert raw[off:off + 4] == OLD
    out = bytearray(raw)
    out[off:off + 4] = NEW
    pe = pefile.PE(data=bytes(out))
    struct.pack_into("<I", out, pe.OPTIONAL_HEADER.get_field_absolute_offset("CheckSum"), pe.generate_checksum())
    assert pefile.PE(data=bytes(out)).verify_checksum()
    return bytes(out)


if __name__ == "__main__":
    result = patch(open(sys.argv[1], "rb").read())
    open(sys.argv[2], "wb").write(result)
    print(hashlib.sha256(result).hexdigest())
