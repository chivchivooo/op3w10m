#!/usr/bin/env python3
"""
Front camera (Sony IMX179), step 2: accept every sensor revision.

Input is the output of patch_imx268_to_imx179_v2.py. The upper four bits of the
chip ID register hold the revision. OnePlus' own library ignores them (mask
0x0FFF), but HP's driver compares all 16 bits and then reports no sensor.

A small routine in unused space after .text applies the mask. If the sensor is
still not found, the log line "Failed to Detect Sensor with Reference ID" shows
0xRRRR000S: RRRR is the value that was read, S is 1 if the read worked.
"""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from pe_image import PEImage, read_checked, write_checked  # noqa: E402

IN_SHA = "90e9a3f6a477f97b60641ee93d8cc38b02ec0db7d20f7753b8065e077ccd7f4d"
OUT_SHA = "817c8b212f4853c13abcdc70726d0d3227f31c2040ec06729dc8de6a634c712f"

VA_HOOK = 0x00408A5C      # bl CCI_ReadReg in SensorDriver_DetectDevice
VA_CCI_READ = 0x0040E810
VA_CAVE = 0x0042C940      # zero padding at the end of .text
VA_FAIL_LOG = 0x00408A2A
VA_FOUND = 0x00408A6A


def encode_thumb2_bl(src_va: int, dst_va: int) -> bytes:
    """Encode 32-bit Thumb-2 BL (T1) from src_va to dst_va."""
    offset = dst_va - (src_va + 4)
    assert -(1 << 24) <= offset < (1 << 24) and (offset & 1) == 0, f"BL out of range: {hex(offset)}"
    imm24 = (offset >> 1) & 0xFFFFFF
    S = (imm24 >> 23) & 1
    I1 = (imm24 >> 22) & 1
    I2 = (imm24 >> 21) & 1
    J1 = (~(I1 ^ S)) & 1
    J2 = (~(I2 ^ S)) & 1
    imm10 = (imm24 >> 11) & 0x3FF
    imm11 = imm24 & 0x7FF
    hw1 = 0xF000 | (S << 10) | imm10
    hw2 = 0xD000 | (J1 << 13) | (J2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def encode_thumb2_b(src_va: int, dst_va: int) -> bytes:
    """Encode 32-bit Thumb-2 B.W (T4) from src_va to dst_va."""
    offset = dst_va - (src_va + 4)
    assert -(1 << 24) <= offset < (1 << 24) and (offset & 1) == 0, f"B.W out of range: {hex(offset)}"
    imm24 = (offset >> 1) & 0xFFFFFF
    S = (imm24 >> 23) & 1
    I1 = (imm24 >> 22) & 1
    I2 = (imm24 >> 21) & 1
    J1 = (~(I1 ^ S)) & 1
    J2 = (~(I2 ^ S)) & 1
    imm10 = (imm24 >> 11) & 0x3FF
    imm11 = imm24 & 0x7FF
    hw1 = 0xF000 | (S << 10) | imm10
    hw2 = 0x9000 | (J1 << 13) | (J2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def build_cave():
    code = encode_thumb2_bl(VA_CAVE, VA_CCI_READ)
    code += struct.pack(
        "<9H",
        0xF8BD, 0x200A,   # ldrh.w r2, [sp, #0xa]   value that was read
        0xB138,           # cbz    r0, fail
        0xF3C2, 0x030B,   # ubfx   r3, r2, #0, #12
        0x9903,           # ldr    r1, [sp, #0xc]   expected ID
        0x428B,           # cmp    r3, r1
        0xD102,           # bne    fail
        0x461A)           # mov    r2, r3
    code += encode_thumb2_b(VA_CAVE + len(code), VA_FOUND)
    code += struct.pack(
        "<4H",
        0x0412,           # fail: lsls r2, r2, #16
        0xB2C0,           # uxtb   r0, r0
        0x4302,           # orrs   r2, r0
        0x4613)           # mov    r3, r2
    return code + encode_thumb2_b(VA_CAVE + len(code), VA_FAIL_LOG)


def main():
    ap = argparse.ArgumentParser(description="Front camera chip ID mask for the OnePlus 3")
    ap.add_argument("--in-sys", type=Path, required=True, help="output of patch_imx268_to_imx179_v2.py")
    ap.add_argument("--out-sys", type=Path, required=True)
    args = ap.parse_args()
    pe = PEImage(read_checked(args.in_sys, IN_SHA))
    cave = build_cave()
    pe.patch(VA_HOOK, encode_thumb2_b(VA_HOOK, VA_CAVE), expected=encode_thumb2_bl(VA_HOOK, VA_CCI_READ))
    pe.patch(VA_CAVE, cave, expected=bytes(len(cave)))
    name, rva, _, _, raw_size, header = pe.sections[0]
    size = VA_CAVE + len(cave) - pe.base - rva
    assert name == ".text" and size <= raw_size
    struct.pack_into("<I", pe.buf, header + 8, size)
    write_checked(args.out_sys, pe.finish(), OUT_SHA)


if __name__ == "__main__":
    main()
