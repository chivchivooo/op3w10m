#!/usr/bin/env python3
"""
qccamflash8996.sys: do not ask HP's battery driver.

Before every "on" the flash driver asks HP's battery driver whether a battery is
present and how much current is allowed. This port uses op3batt.sys, which does
not answer that request, so the light stays off. Two functions now answer by
themselves: "no battery" (the driver then uses its safe 50 mA setting) and
"limit 0" for the photo flash.
"""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from pe_image import PEImage, read_checked, write_checked  # noqa: E402

IN_SHA = "6c073fce068c3716c28e76702c57b7eafae90dbdd17069b36e02a27d9c6debb7"
OUT_SHA = "2023fe60878711d77a341e36fdc303c9a7393298454311287a3d2effd331322c"


def main():
    ap = argparse.ArgumentParser(description="Flashlight without HP's battery driver")
    ap.add_argument("--in-sys", type=Path, required=True, help="qccamflash8996.sys from the HP Elite x3")
    ap.add_argument("--out-sys", type=Path, required=True)
    args = ap.parse_args()
    pe = PEImage(read_checked(args.in_sys, IN_SHA))
    # movs r3, #0 ; strb r3, [r0] ; movs r0, #1 ; bx lr
    pe.patch(0x4045F0, bytes.fromhex("0023037001207047"), expected=bytes.fromhex("2de970480df10c0b"))
    # movs r3, #0 ; str r3, [r0] ; movs r0, #1 ; bx lr
    pe.patch(0x404674, bytes.fromhex("0023036001207047"), expected=bytes.fromhex("2de930480df1080b"))
    write_checked(args.out_sys, pe.finish(), OUT_SHA)


if __name__ == "__main__":
    main()
