#!/usr/bin/env python3
"""
qcpmic8996.sys: switch on the flash LED part of the second power chip.

Input is the output of ../qcpmic_sid2_fix/patch_qcpmic_sid2.py. The second power
chip in the OnePlus 3 reports revision subtype 0x13 (PMI8996). HP's driver knows
subtypes 9..0x11 only and skips the whole chip, so the flash LED is refused.

This patch sets up the flash table only. Charger, supplies and all other parts
of the chip stay off, as before. Treating the chip as a known model would make
the driver write charger settings at start.
"""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from pe_image import PEImage, read_checked, write_checked  # noqa: E402

IN_SHA = "bd54f0b24aaa60086337a3a6c6759bb99d126ae62ba5216add6e55eaa51f0a65"
OUT_SHA = "d818817a5b3bfcd704e213e61ad2e345952131dd52f69a0ed6ecd7a970dee05c"

VA_UNKNOWN_CHIP = 0x437A20  # trace message in the "unknown chip" path
VA_FLASH_TABLE = 0x4381D0
VA_CONTINUE = 0x4378BA
VA_MODULE_OFF = 0x4148C6


def bl(src, dst):
    d = dst - (src + 4)
    s, i1, i2 = int(d < 0), d >> 23 & 1, d >> 22 & 1
    return struct.pack("<HH", 0xF000 | s << 10 | d >> 12 & 0x3FF,
                       0xD000 | (i1 ^ 1 ^ s) << 13 | (i2 ^ 1 ^ s) << 11 | d >> 1 & 0x7FF)


def main():
    ap = argparse.ArgumentParser(description="Flash LED on the PMI8996 for the OnePlus 3")
    ap.add_argument("--in-sys", type=Path, required=True, help="output of patch_qcpmic_sid2.py")
    ap.add_argument("--out-sys", type=Path, required=True)
    args = ap.parse_args()
    pe = PEImage(read_checked(args.in_sys, IN_SHA))

    end = VA_UNKNOWN_CHIP + 20
    code = struct.pack("<H", 0xB100 | (end - VA_UNKNOWN_CHIP - 4 >> 1) << 3 | 5)  # cbz r5, end (first chip)
    code += struct.pack("<HH", 0x230A, 0x60FB)          # movs r3, #0xa ; str r3, [r7, #0xc]   known model
    code += struct.pack("<HHH", 0x4628, 0xF107, 0x0108)  # mov r0, r5 ; add.w r1, r7, #8
    code += bl(VA_UNKNOWN_CHIP + len(code), VA_FLASH_TABLE)
    code += struct.pack("<HH", 0x2312, 0x60FB)          # movs r3, #0x12 ; str r3, [r7, #0xc]  unknown again
    assert len(code) == 20
    code += struct.pack("<H", 0xE000 | VA_CONTINUE - (end + 4) >> 1 & 0x7FF)     # end: b continue
    pe.patch(VA_UNKNOWN_CHIP, code, expected=bytes.fromhex("3268136a"))

    # "Module off" no longer fails on a charger step that stays off
    pe.patch(VA_MODULE_OFF, bytes.fromhex("ff2b"), expected=bytes.fromhex("0a2b"))
    write_checked(args.out_sys, pe.finish(), OUT_SHA)


if __name__ == "__main__":
    main()
