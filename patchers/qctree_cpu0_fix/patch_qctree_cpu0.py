#!/usr/bin/env python3
"""
patch_qctree_cpu0.py — Standalone reproducible binary patcher for retail HP Elite x3
ARM32 TrustZone driver `QcTree8996.sys` -> `QcTree8996.bypass4_cpu0.sys`.

Eliminates BugCheck 0x101 (CLOCK_WATCHDOG_TIMEOUT) on OnePlus 3 MSM8996 (27-for-27
consecutive live boots) by pinning EVERY TrustZone SMC call (`TREE_SMC` legacy SMC0
and ARMv8 SMC1) to CPU0 via position-independent Thumb-2 wrappers when IRQL < DISPATCH_LEVEL,
plus redirecting HP's `TZAPPS` GPT TypeGUID to Microsoft Basic Data (`EFIESP:\\tzapps\\fpctzapp.mbn`)
and NOPing HP-specific `qcom.tz.winsecapp`/`uefisecapp` checks.

Accepts either:
  - Stock HP Elite x3 `QcTree8996.sys` (SHA-256 c7314d0a64a96902...)
  - Intermediate `QcTree8996.bypass3_cpu0.sys` (SHA-256 a0183b137b44a357...)

Produces bit-identical `QcTree8996.bypass4_cpu0.sys` (81,512 B):
  SHA-256: 05dc87e78f7ad71ce48a41e092bb4ebe41dc44e3c39980ee849925e6a05ed839

Usage:
  python patch_qctree_cpu0.py --input <stock_QcTree8996.sys> --output <QcTree8996.bypass4_cpu0.sys> [--verify]
"""

import argparse
import hashlib
import pathlib
import struct
import sys

STOCK_SHA256 = "c7314d0a64a96902d48290771949f1386a0695061f26932ab116ff66ee94379a"
BYPASS3_SHA256 = "a0183b137b44a357cc5d079df783a01ff1ae323d2318e518320659b5afdb99a1"
EXPECTED_OUT_SHA256 = "05dc87e78f7ad71ce48a41e092bb4ebe41dc44e3c39980ee849925e6a05ed839"

IMG_BASE = 0x00400000
IAT_IRQL = 0x00411000      # HAL.dll!KeGetCurrentIrql
IAT_SETAFF = 0x00411050    # ntoskrnl.exe!KeSetSystemAffinityThreadEx
IAT_REVAFF = 0x00411054    # ntoskrnl.exe!KeRevertToUserAffinityThreadEx
ORIG_SMC0 = 0x00401000     # legacy SMC (r0 -> r0)
ORIG_SMC1 = 0x00401010     # ARMv8 SMC  (r0..r3 -> r0)
WRAP_SMC0_VA = 0x00401050  # inside TREE_SMC slack (file off 0x450)
WRAP_SMC1_VA = 0x004010B0  # inside TREE_SMC slack (file off 0x4B0)
NEW_TREE_SMC_VSZ = 0x00000140

# Stage 1 (bypass2): NOP HP winsecapp/uefisecapp checks + redirect TZAPPS GPT TypeGUID
# {14d11c40-2a3d-4f97-882d-103a1ec09333} -> Microsoft Basic Data {ebd0a0a2-b9e5-4433-87c0-68b6b72699c7}
BYPASS2_PATCHES = [
    (0x0877A, bytes.fromhex("1ddb"), bytes.fromhex("00bf")),
    (0x0879A, bytes.fromhex("0ddb"), bytes.fromhex("00bf")),
    (
        0x0E37C,
        bytes.fromhex("401cd1143d2a974f882d103a1ec09333"),
        bytes.fromhex("a2a0d0ebe5b9334487c068b6b72699c7"),
    ),
]

# Stage 2 (bypass3): NOP remaining non-CPU0 branch checks in QcTree8996 dispatch
BYPASS3_PATCHES = [
    (0x0526A, bytes.fromhex("04d0"), bytes.fromhex("00bf")),
    (0x052A8, bytes.fromhex("03d0"), bytes.fromhex("00bf")),
    (0x07B36, bytes.fromhex("04d0"), bytes.fromhex("00bf")),
    (0x07B74, bytes.fromhex("03d0"), bytes.fromhex("00bf")),
    (0x09C42, bytes.fromhex("04d0"), bytes.fromhex("00bf")),
    (0x09C80, bytes.fromhex("03d0"), bytes.fromhex("00bf")),
]

# Pre-assembled position-independent (ZERO relocs!) Thumb-2 CPU0 wrappers for
# TREE_SMC slack @ VA 0x00401050..0x0040111C (file offset 0x450..0x51C).
# Source assembly:
#   smc0_cpu0 (@ 0x401050):
#     if (KeGetCurrentIrql() < DISPATCH_LEVEL) prev = KeSetSystemAffinityThreadEx(1);
#     rc = orig_smc0(r0);
#     if (pinned) KeRevertToUserAffinityThreadEx(prev);
#     return rc;
#   smc1_cpu0 (@ 0x4010B0):
#     if (KeGetCurrentIrql() < DISPATCH_LEVEL) prev = KeSetSystemAffinityThreadEx(1);
#     rc = orig_smc1(r0, r1, r2, r3);
#     if (pinned) KeRevertToUserAffinityThreadEx(prev);
#     return rc;
SMC_CPU0_WRAPPER_BLOB = bytes.fromhex(
    # 0x00401050: smc0_cpu0 (0x54 B) + 0x0C B zero pad to 0x4010B0
    "70b5044600250026dff838307b441b689847022808d2dff8303000bf7b441b68"
    "01209847064601252046fff7c1ff044635b1dff8183000bf7b441b6830469847"
    "204670bda0ff0000e0ff0000c8ff000000000000000000000000000000000000"
    # 0x004010B0: smc1_cpu0 (0x6C B)
    "2de9f04704460d4616461f464ff000084ff00009dff848307b441b6898470228"
    "09d2dff8403000bf7b441b680120984781464ff001082046294632463b46fff7"
    "8fff0446b8f1000f06d0dff81c3000bf7b441b68484698472046bde8f08700bf"
    "34ff000074ff000050ff0000"
)

BL_PATCHES = [
    (0x0040A600, ORIG_SMC0, WRAP_SMC0_VA),
    (0x0040A96E, ORIG_SMC0, WRAP_SMC0_VA),
    (0x0040ABA6, ORIG_SMC1, WRAP_SMC1_VA),
]


def encode_thumb2_bl(src_va: int, dst_va: int) -> bytes:
    disp = dst_va - (src_va + 4)
    assert disp % 2 == 0 and -0x1000000 <= disp < 0x1000000
    s = (disp >> 24) & 1
    i1 = (disp >> 23) & 1
    i2 = (disp >> 22) & 1
    j1 = (~(i1 ^ s)) & 1
    j2 = (~(i2 ^ s)) & 1
    imm10 = (disp >> 12) & 0x3FF
    imm11 = (disp >> 1) & 0x7FF
    hw1 = 0xF000 | (s << 10) | imm10
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def pe_checksum(data: bytes) -> int:
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    csum_off = pe_off + 24 + 64
    s = 0
    for i in range(0, len(data), 2):
        if i == csum_off or i == csum_off + 2:
            continue
        w = data[i] | ((data[i + 1] if i + 1 < len(data) else 0) << 8)
        s += w
        s = (s & 0xFFFF) + (s >> 16)
    s = (s & 0xFFFF) + (s >> 16)
    return (s + len(data)) & 0xFFFFFFFF


def patch_qctree(raw: bytes) -> bytes:
    sha = hashlib.sha256(raw).hexdigest()
    if len(raw) != 81512:
        raise SystemExit(f"ERROR: Unexpected file size {len(raw)} (expected 81512)")
    buf = bytearray(raw)

    if sha == STOCK_SHA256:
        for off, old, new in BYPASS2_PATCHES + BYPASS3_PATCHES:
            got = bytes(buf[off:off + len(old)])
            assert got == old, f"Stock mismatch @ 0x{off:05x}: got {got.hex()}, expected {old.hex()}"
            buf[off:off + len(new)] = new
    elif sha == BYPASS3_SHA256:
        pass
    else:
        raise SystemExit(
            f"ERROR: Unrecognized input SHA-256 {sha}\n"
            f"  Expected stock HP QcTree8996.sys ({STOCK_SHA256}) or bypass3 ({BYPASS3_SHA256})"
        )

    # Verify TREE_SMC slack @ 0x450..0x450+len is zero and inject PIC Thumb-2 wrappers
    slack_end = 0x450 + len(SMC_CPU0_WRAPPER_BLOB)
    assert all(b == 0 for b in buf[0x450:slack_end]), "TREE_SMC slack is not zero!"
    buf[0x450:slack_end] = SMC_CPU0_WRAPPER_BLOB

    # Update TREE_SMC VirtualSize (0x48 -> 0x140)
    pe_off = struct.unpack_from("<I", buf, 0x3C)[0]
    opt_sz = struct.unpack_from("<H", buf, pe_off + 20)[0]
    sec0_off = pe_off + 24 + opt_sz
    assert buf[sec0_off:sec0_off + 8] == b"TREE_SMC"
    assert struct.unpack_from("<I", buf, sec0_off + 8)[0] == 0x48
    struct.pack_into("<I", buf, sec0_off + 8, NEW_TREE_SMC_VSZ)

    # Redirect all 3 BL call sites in .text (VA 0x403000 -> file off 0x800)
    for site_va, old_tgt, new_tgt in BL_PATCHES:
        fo = 0x800 + (site_va - 0x00403000)
        exp_old = encode_thumb2_bl(site_va, old_tgt)
        got = bytes(buf[fo:fo + 4])
        assert got == exp_old, f"BL mismatch @ 0x{site_va:08x}: got {got.hex()}, exp {exp_old.hex()}"
        buf[fo:fo + 4] = encode_thumb2_bl(site_va, new_tgt)

    # Recompute PE CheckSum while preserving exact 81,512 B size & cert table layout
    csum_off = pe_off + 24 + 64
    new_csum = pe_checksum(bytes(buf))
    struct.pack_into("<I", buf, csum_off, new_csum)
    out = bytes(buf)

    out_sha = hashlib.sha256(out).hexdigest()
    assert out_sha == EXPECTED_OUT_SHA256, f"Output SHA-256 mismatch: {out_sha} != {EXPECTED_OUT_SHA256}"
    return out


def verify_unicorn(bp4: bytes):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
    from unicorn.arm_const import (
        UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
        UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
        UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
    )

    RELOC_BASE = 0x8FBD0000
    STUB_IRQL = 0x8FFE0000
    STUB_SETAFF = 0x8FFE0100
    STUB_REVAFF = 0x8FFE0200
    STUB_RET = 0x8FFE0300
    STACK_BASE = 0x8FFF0000
    BUF_ARGS = 0x8FFF8000
    BUF_OUTR6 = 0x8FFF8100

    for case_name, is_smc1, init_irql, prev_aff_ret in [
        ("smc0_irql0_unpinned", False, 0, 0),
        ("smc0_irql0_nested", False, 0, 1),
        ("smc0_irql1_apc", False, 1, 0),
        ("smc0_irql2_dispatch", False, 2, 0),
        ("smc1_irql0_unpinned", True, 0, 0),
        ("smc1_irql0_nested", True, 0, 1),
        ("smc1_irql1_apc", True, 1, 0),
        ("smc1_irql2_dispatch", True, 2, 0),
    ]:
        mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        mu.mem_map(RELOC_BASE, 0x18000)
        mu.mem_map(STUB_IRQL, 0x1000)
        mu.mem_map(STACK_BASE, 0x10000)
        mu.mem_write(RELOC_BASE + 0x1000, bp4[0x400:0x600])
        mu.mem_write(RELOC_BASE + 0x3000, bp4[0x800:0x800 + 0xD600])
        mu.mem_write(RELOC_BASE + 0x11000, struct.pack("<I", STUB_IRQL | 1))
        mu.mem_write(RELOC_BASE + 0x11050, struct.pack("<I", STUB_SETAFF | 1))
        mu.mem_write(RELOC_BASE + 0x11054, struct.pack("<I", STUB_REVAFF | 1))
        for s in (STUB_IRQL, STUB_SETAFF, STUB_REVAFF):
            mu.mem_write(s, b"\x70\x47")
        mu.mem_write(STUB_RET, b"\x00\xbf\x00\xbf")
        if is_smc1:
            mu.mem_write(BUF_ARGS, struct.pack("<4I", 0x11111111, 0x22222222, 0x33333333, 0x44444444))
            mu.mem_write(BUF_OUTR6, struct.pack("<I", 0))

        events = []
        pinned = {"cpu0": False}

        def hook_code(uc, addr, size, _):
            assert uc.reg_read(UC_ARM_REG_SP) % 8 == 0 or addr not in (STUB_IRQL, STUB_SETAFF, STUB_REVAFF)
            if addr == STUB_IRQL:
                events.append(("IRQL", init_irql))
                uc.reg_write(UC_ARM_REG_R0, init_irql)
            elif addr == STUB_SETAFF:
                assert uc.reg_read(UC_ARM_REG_R0) == 1
                pinned["cpu0"] = True
                events.append(("SETAFF", 1, prev_aff_ret))
                uc.reg_write(UC_ARM_REG_R0, prev_aff_ret)
            elif addr == STUB_REVAFF:
                assert uc.reg_read(UC_ARM_REG_R0) == prev_aff_ret
                pinned["cpu0"] = False
                events.append(("REVAFF", prev_aff_ret))
            elif addr == RELOC_BASE + 0x1006:
                events.append(("SMC0", pinned["cpu0"]))
                uc.reg_write(UC_ARM_REG_R0, 0)
                uc.reg_write(UC_ARM_REG_PC, (RELOC_BASE + 0x100A) | 1)
            elif addr == RELOC_BASE + 0x102A:
                events.append(("SMC1", pinned["cpu0"]))
                uc.reg_write(UC_ARM_REG_R0, 0)
                uc.reg_write(UC_ARM_REG_R1, 0xAAAA1111)
                uc.reg_write(UC_ARM_REG_R2, 0xBBBB2222)
                uc.reg_write(UC_ARM_REG_R3, 0xCCCC3333)
                uc.reg_write(UC_ARM_REG_R6, 0xDDDD6666)
                uc.reg_write(UC_ARM_REG_PC, (RELOC_BASE + 0x102E) | 1)

        mu.hook_add(UC_HOOK_CODE, hook_code)
        sentinels = {
            UC_ARM_REG_R4: 0xDEAD0004, UC_ARM_REG_R5: 0xDEAD0005, UC_ARM_REG_R6: 0xDEAD0006,
            UC_ARM_REG_R7: 0xDEAD0007, UC_ARM_REG_R8: 0xDEAD0008, UC_ARM_REG_R9: 0xDEAD0009,
            UC_ARM_REG_R10: 0xDEAD000A, UC_ARM_REG_R11: 0xDEAD000B, UC_ARM_REG_SP: STACK_BASE + 0x4000,
        }
        for reg, val in sentinels.items():
            mu.reg_write(reg, val)
        mu.reg_write(UC_ARM_REG_LR, STUB_RET | 1)
        if is_smc1:
            mu.reg_write(UC_ARM_REG_R0, 0x02000105)
            mu.reg_write(UC_ARM_REG_R1, 0x00000004)
            mu.reg_write(UC_ARM_REG_R2, BUF_ARGS)
            mu.reg_write(UC_ARM_REG_R3, BUF_OUTR6)
            entry = RELOC_BASE + (WRAP_SMC1_VA - IMG_BASE)
        else:
            mu.reg_write(UC_ARM_REG_R0, 0xCAFEBABE)
            entry = RELOC_BASE + (WRAP_SMC0_VA - IMG_BASE)

        mu.emu_start(entry | 1, STUB_RET, timeout=2_000_000, count=500)
        assert mu.reg_read(UC_ARM_REG_R0) == 0
        for reg, val in sentinels.items():
            assert mu.reg_read(reg) == val
        if init_irql < 2:
            assert events == [("IRQL", init_irql), ("SETAFF", 1, prev_aff_ret), ("SMC1" if is_smc1 else "SMC0", True), ("REVAFF", prev_aff_ret)]
        else:
            assert events == [("IRQL", init_irql), ("SMC1" if is_smc1 else "SMC0", False)]
        print(f"  [PASS] Unicorn {case_name}: {events}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--input", "-i", required=True, type=pathlib.Path, help="Path to stock HP QcTree8996.sys")
    ap.add_argument("--output", "-o", required=True, type=pathlib.Path, help="Output path for QcTree8996.bypass4_cpu0.sys")
    ap.add_argument("--verify", action="store_true", help="Run Unicorn ARM32 Thumb execution verification")
    args = ap.parse_args()

    out = patch_qctree(args.input.read_bytes())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(out)
    print(f"Wrote {args.output} ({len(out)} B) SHA-256={hashlib.sha256(out).hexdigest()}")

    if args.verify:
        verify_unicorn(out)
        print("ALL_BYPASS4_UNICORN_TESTS_PASSED")


if __name__ == "__main__":
    main()
