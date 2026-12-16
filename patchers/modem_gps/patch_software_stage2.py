#!/usr/bin/env python3
"""
patch_software_stage2.py — Surgical, zero-structural-churn Windows SOFTWARE hive
patcher for OnePlus 3 Cellular Stage-2 (LTE / 3G / 2G network mode UX unlocks).

Flips ONLY three existing REG_DWORD values from 1 -> 0 in-place (preserving 100%
of all other hive cells, ACLs, and MVSettings):
  1. Microsoft\\Cellular\\MVSettings\\IMSISpecific\\Default\\CellUX\\HideHighestSpeed4GOnly   = 0
  2. Microsoft\\Cellular\\MVSettings\\IMSISpecific\\Default\\CellUX\\HideHighestSpeed3GOnly   = 0
  3. Microsoft\\Cellular\\MVSettings\\IMSISpecific\\Default\\CellUX\\HideHighestSpeed4G3GOnly = 0

Also verifies critical untouched Stage-2 cellular defaults:
  - CellUX\\ShowViewAPN == 1 (manual Internet APN entry enabled)
  - CellUX\\HideMMSAPN  == 0 (manual MMS APN entry enabled)
  - CellData\\DisableAoAc == 1 (shared-memory modem AoAc disabled)
  - IhvRilProxy\\NumberOfModems == 1 (1 modem hosting Dual-SIM DSDS slots)
  - Qualcomm\\RIL\\Driver0\\Timeout\\Indication\\InternalIndicationUIMCardStatus == 120000

Usage:
  python patch_software_stage2.py <in_SOFTWARE> <out_SOFTWARE>
  python patch_software_stage2.py --verify-only <SOFTWARE>
"""
import argparse
import hashlib
import struct
from pathlib import Path
from Registry import Registry

CELLUX_KEY = "Microsoft\\Cellular\\MVSettings\\IMSISpecific\\Default\\CellUX"
DWORD_TARGETS = [
    (CELLUX_KEY, "HideHighestSpeed4GOnly", 0, (0, 1)),
    (CELLUX_KEY, "HideHighestSpeed3GOnly", 0, (0, 1)),
    (CELLUX_KEY, "HideHighestSpeed4G3GOnly", 0, (0, 1)),
]

INVARIANTS = [
    (CELLUX_KEY, "ShowViewAPN", 1),
    (CELLUX_KEY, "HideMMSAPN", 0),
    ("Microsoft\\Cellular\\MVSettings\\IMSISpecific\\Default\\CellData", "DisableAoAc", 1),
    ("Microsoft\\Cellular\\IhvRilProxy", "NumberOfModems", 1),
    ("Qualcomm\\RIL\\Driver0\\Timeout\\Indication", "InternalIndicationUIMCardStatus", 120000),
]


def regf_header_checksum(buf: bytes) -> int:
    csum = 0
    for off in range(0, 0x1FC, 4):
        csum ^= struct.unpack_from("<I", buf, off)[0]
    if csum == 0xFFFFFFFF:
        csum = 0xFFFFFFFE
    elif csum == 0:
        csum = 1
    return csum


def verify_hive(path: Path) -> None:
    raw = path.read_bytes()
    assert raw[:4] == b"regf", f"{path}: invalid regf magic"
    seq1, seq2 = struct.unpack_from("<II", raw, 4)
    stored_csum = struct.unpack_from("<I", raw, 0x1FC)[0]
    calc_csum = regf_header_checksum(raw)
    assert stored_csum == calc_csum, f"Header checksum mismatch: stored=0x{stored_csum:08X} != calc=0x{calc_csum:08X}"
    assert seq1 == seq2, f"Hive dirty sequence mismatch: seq1={seq1} != seq2={seq2}"

    reg = Registry.Registry(str(path))
    for kpath, vname, exp_val, _ in DWORD_TARGETS:
        v = reg.open(kpath).value(vname)
        assert v.value_type() == Registry.RegDWord
        got = v.value()
        assert got == exp_val, f"{kpath}\\{vname}: got {got}, expected {exp_val}"
        print(f"  VERIFY OK: {kpath}\\{vname} = {got}")

    for kpath, vname, exp_val in INVARIANTS:
        got = reg.open(kpath).value(vname).value()
        assert got == exp_val, f"Invariant failed: {kpath}\\{vname} = {got} != {exp_val}"
        print(f"  INVARIANT OK: {kpath}\\{vname} = {got}")

    print(f"  VERIFY OK: regf seq1==seq2=={seq1}, csum=0x{stored_csum:08X}, size={len(raw)}, sha256={hashlib.sha256(raw).hexdigest()}")


def patch_hive(in_path: Path, out_path: Path) -> None:
    orig = in_path.read_bytes()
    assert orig[:4] == b"regf", f"{in_path}: invalid regf magic"
    buf = bytearray(orig)

    reg = Registry.Registry(str(in_path))
    patched_offsets = []
    for kpath, vname, new_val, allowed_old in DWORD_TARGETS:
        v = reg.open(kpath).value(vname)
        assert v.value_type() == Registry.RegDWord
        vk_off = v._vkrecord.offset()
        assert buf[vk_off:vk_off + 2] == b"vk"
        name_len = struct.unpack_from("<H", buf, vk_off + 2)[0]
        data_len = struct.unpack_from("<I", buf, vk_off + 4)[0]
        old_val = struct.unpack_from("<I", buf, vk_off + 8)[0]
        val_type = struct.unpack_from("<I", buf, vk_off + 12)[0]
        vk_name = buf[vk_off + 20 : vk_off + 20 + name_len].decode("ascii", "ignore")
        assert vk_name == vname, f"VK name mismatch: {vk_name!r} != {vname!r}"
        assert val_type == 4
        assert data_len == 0x80000004, f"Expected inline DWORD, got 0x{data_len:08X}"
        assert old_val in allowed_old, f"Unexpected existing {vname}={old_val}"
        struct.pack_into("<I", buf, vk_off + 8, new_val)
        patched_offsets.append((kpath, vk_off + 8, old_val, new_val))
        print(f"  PATCHED {kpath}\\{vname} @ file+0x{vk_off+8:06X}: {old_val} -> {new_val}")

    seq1, seq2 = struct.unpack_from("<II", buf, 4)
    new_seq = (max(seq1, seq2) + 1) & 0xFFFFFFFF
    struct.pack_into("<II", buf, 4, new_seq, new_seq)
    new_csum = regf_header_checksum(bytes(buf))
    struct.pack_into("<I", buf, 0x1FC, new_csum)

    diff_bytes = [i for i in range(len(orig)) if orig[i] != buf[i]]
    allowed = set(range(4, 12)) | set(range(0x1FC, 0x200))
    for _, off, _, _ in patched_offsets:
        allowed |= set(range(off, off + 4))
    unexpected = [i for i in diff_bytes if i not in allowed]
    assert not unexpected, f"Unexpected modified byte offsets: {unexpected[:10]}"

    out_path.write_bytes(bytes(buf))
    print(f"Wrote {out_path} ({len(buf)} B, {len(diff_bytes)} total changed bytes)")
    verify_hive(out_path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--verify-only", action="store_true")
    ap.add_argument("src", type=Path)
    ap.add_argument("dst", type=Path, nargs="?")
    args = ap.parse_args()
    if args.verify_only:
        verify_hive(args.src)
    else:
        if args.dst is None:
            ap.error("output hive path required")
        patch_hive(args.src, args.dst)


if __name__ == "__main__":
    main()
