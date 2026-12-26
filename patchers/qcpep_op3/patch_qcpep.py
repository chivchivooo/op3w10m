#!/usr/bin/env python3
"""
qcpep8996.sys: the HP Elite x3 power driver, made to work on the OnePlus 3.

  - GPLL0, GPLL4, MMPLL0 and MMPLL1 stay on. HP's driver drops the CPU's vote
    for them at start, which stops the phone while Windows starts.
  - The "LDRS" ACPI step is skipped. It also stops the phone at start.
  - The wake-up table shared with the RPM (power) firmware has 96 pins, so each
    field is 12 bytes. HP's driver uses 8 and overwrites the wake-up pins.

The result is unsigned. Service "qcpep" must have Start = 3, otherwise the
Windows loader checks the signature and stops with 0xC0000428.
"""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from pe_image import PEImage, read_checked, write_checked  # noqa: E402

IN_SHA = "139fa050dfc6bbf8338d5537a4e6ebf4f930749dde4d39ef1aca93362cb258a0"
OUT_SHA = "d1d3a4dfb02e20fb86fe1182479f901faf5caec2d561f31cd388cc1cff2b2034"

PLL_VOTE_MASKS = ((0x4F9198, 0x01), (0x4F91A8, 0x10), (0x4F91B8, 0x01), (0x4F91C8, 0x02))
RPM_TABLE_OFFSETS = ((0x4478CC, 0x10, 0x14), (0x4478D2, 0x18, 0x20), (0x4478D8, 0x20, 0x2C), (0x4478DE, 0x28, 0x38))


def add_r3_r2(value):
    return struct.pack("<HH", 0xF102, 0x0300 | value)  # add.w r3, r2, #value


def main():
    ap = argparse.ArgumentParser(description="Power driver for the OnePlus 3")
    ap.add_argument("--in-sys", type=Path, required=True, help="qcpep8996.sys from the HP Elite x3")
    ap.add_argument("--out-sys", type=Path, required=True)
    args = ap.parse_args()
    pe = PEImage(read_checked(args.in_sys, IN_SHA))
    for va, mask in PLL_VOTE_MASKS:
        pe.patch(va, bytes(4), expected=struct.pack("<I", mask))
    # bl LDRS -> movs r0, #0 ; nop
    pe.patch(0x41A5F6, bytes.fromhex("002000bf"), expected=bytes.fromhex("24f179fc"))
    for va, old, new in RPM_TABLE_OFFSETS:
        pe.patch(va, add_r3_r2(new), expected=add_r3_r2(old))
    write_checked(args.out_sys, pe.finish(), OUT_SHA)


if __name__ == "__main__":
    main()
