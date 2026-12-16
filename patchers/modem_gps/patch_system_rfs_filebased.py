#!/usr/bin/env python3
"""
patch_system_rfs_filebased.py — Surgical, zero-structural-churn Windows SYSTEM
registry hive patcher for OnePlus 3 Stage-1 Modem EFS safety.

Flips ONLY two existing REG_DWORD values from 0 -> 1 in-place (preserving 100%
of all other hive cells, security descriptors, ACLs, and DriverDatabase data):
  1. ControlSet001\\Services\\QCREMOTEFS\\FileBased = 1
  2. DriverDatabase\\DriverPackages\\qcremotefs.wp8996.inf_arm_01d303c4d86a7f7d\\
     Configurations\\REMOTEFS_Device.NT\\Services\\QCREMOTEFS\\FileBased = 1

Why BOTH are mandatory:
  - qcremotefs8996.sys EvtDriverDeviceAdd (0x40e324) reads Services\\QCREMOTEFS\\FileBased.
    When FileBased == 1, RfsOpen (0x403be4) ALWAYS routes to RfsOpenFile (0x40329c)
    targeting \\DosDevices\\C:\\DPP\\bootmodem_fs{1,2,g,c}, making RfsOpenPartition /
    PhysicalDrive0 / Harddisk0 100% unreachable (zero risk to sdf1/sdf2/sde7/sdf3/sda2).
  - DriverDatabase's REMOTEFS_Device.NT\\Services\\QCREMOTEFS\\FileBased defaults to 0
    and would overwrite Services\\QCREMOTEFS\\FileBased back to 0 on first PnP install
    of ACPI\\QCOM2423 unless also patched to 1!

Updates regf primary/secondary sequence numbers and recomputes the exact 32-bit
XOR header checksum at offset 0x1FC. Verifies both patched keys via python-registry.

Usage:
  python patch_system_rfs_filebased.py <input_SYSTEM> <output_SYSTEM>
  python patch_system_rfs_filebased.py --verify-only <patched_SYSTEM>
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path
from Registry import Registry

TARGET_PATHS = [
    ("ControlSet001\\Services\\QCREMOTEFS", "FileBased"),
    ("DriverDatabase\\DriverPackages\\qcremotefs.wp8996.inf_arm_01d303c4d86a7f7d"
     "\\Configurations\\REMOTEFS_Device.NT\\Services\\QCREMOTEFS", "FileBased"),
]

def regf_header_checksum(buf: bytes) -> int:
    # Standard Windows regf header checksum: XOR of first 127 uint32s (0x000..0x1FB)
    csum = 0
    for off in range(0, 0x1FC, 4):
        csum ^= struct.unpack_from("<I", buf, off)[0]
    if csum == 0xFFFFFFFF:
        csum = 0xFFFFFFFE
    elif csum == 0:
        csum = 1
    return csum

def verify_hive(path: Path, expected_val: int = 1) -> None:
    raw = path.read_bytes()
    assert raw[:4] == b"regf", f"{path}: invalid regf magic"
    seq1, seq2 = struct.unpack_from("<II", raw, 4)
    stored_csum = struct.unpack_from("<I", raw, 0x1FC)[0]
    calc_csum = regf_header_checksum(raw)
    assert stored_csum == calc_csum, f"Header checksum mismatch: stored=0x{stored_csum:08X} != calc=0x{calc_csum:08X}"
    assert seq1 == seq2, f"Hive dirty sequence mismatch: seq1={seq1} != seq2={seq2}"

    reg = Registry.Registry(str(path))
    for kpath, vname in TARGET_PATHS:
        k = reg.open(kpath)
        v = k.value(vname)
        assert v.value_type() == Registry.RegDWord, f"{kpath}\\{vname}: not REG_DWORD"
        got = v.value()
        assert got == expected_val, f"{kpath}\\{vname}: got {got}, expected {expected_val}"
        print(f"  VERIFY OK: {kpath}\\{vname} = {got} (REG_DWORD)")
    # Also verify PartitionNum stays 0 (never 4/GppRW)
    pnum = reg.open("ControlSet001\\Services\\QCREMOTEFS").value("PartitionNum").value()
    assert pnum == 0, f"Unexpected PartitionNum={pnum}"
    print(f"  VERIFY OK: ControlSet001\\Services\\QCREMOTEFS\\PartitionNum = {pnum}")
    print(f"  VERIFY OK: regf seq1==seq2=={seq1}, header checksum=0x{stored_csum:08X}, sha256={hashlib.sha256(raw).hexdigest()}")

def patch_hive(in_path: Path, out_path: Path) -> None:
    orig = in_path.read_bytes()
    assert orig[:4] == b"regf", f"{in_path}: invalid regf magic"
    buf = bytearray(orig)

    reg = Registry.Registry(str(in_path))
    patched_offsets = []
    for kpath, vname in TARGET_PATHS:
        k = reg.open(kpath)
        v = k.value(vname)
        assert v.value_type() == Registry.RegDWord, f"{kpath}\\{vname}: not REG_DWORD"
        vk = v._vkrecord
        vk_off = vk.offset()
        # Sanity check VK signature ('vk'), inline DWORD flag (0x80000004), type (4), name ('FileBased')
        assert buf[vk_off:vk_off + 2] == b"vk", f"Unexpected signature at 0x{vk_off:X}"
        name_len = struct.unpack_from("<H", buf, vk_off + 2)[0]
        data_len = struct.unpack_from("<I", buf, vk_off + 4)[0]
        data_off_val = struct.unpack_from("<I", buf, vk_off + 8)[0]
        val_type = struct.unpack_from("<I", buf, vk_off + 12)[0]
        vk_name = buf[vk_off + 20 : vk_off + 20 + name_len].decode("ascii", "ignore")
        assert vk_name == vname, f"VK name mismatch at 0x{vk_off:X}: {vk_name!r} != {vname!r}"
        assert val_type == 4, f"VK type mismatch at 0x{vk_off:X}: {val_type}"
        assert data_len == 0x80000004, f"Expected inline DWORD (0x80000004) at 0x{vk_off:X}, got 0x{data_len:08X}"
        assert data_off_val in (0, 1), f"Unexpected existing FileBased={data_off_val} at 0x{vk_off:X}"
        struct.pack_into("<I", buf, vk_off + 8, 1)
        patched_offsets.append((kpath, vk_off + 8, data_off_val, 1))
        print(f"  PATCHED {kpath}\\{vname} @ file+0x{vk_off+8:06X}: {data_off_val} -> 1")

    # Bump regf Seq1 & Seq2 identically (clean hive) and update header checksum
    seq1, seq2 = struct.unpack_from("<II", buf, 4)
    new_seq = (max(seq1, seq2) + 1) & 0xFFFFFFFF
    struct.pack_into("<II", buf, 4, new_seq, new_seq)
    new_csum = regf_header_checksum(bytes(buf))
    struct.pack_into("<I", buf, 0x1FC, new_csum)

    # Confirm ONLY header seq/checksum + the 2 target VK inline DWORDs changed
    diff_bytes = [i for i in range(len(orig)) if orig[i] != buf[i]]
    allowed = set(range(4, 12)) | set(range(0x1FC, 0x200))
    for _, off, _, _ in patched_offsets:
        allowed |= set(range(off, off + 4))
    unexpected = [i for i in diff_bytes if i not in allowed]
    assert not unexpected, f"Unexpected modified byte offsets: {unexpected[:10]}"

    out_path.write_bytes(bytes(buf))
    print(f"Wrote {out_path} ({len(buf)} B, {len(diff_bytes)} total changed bytes)")
    verify_hive(out_path, expected_val=1)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--verify-only", action="store_true")
    ap.add_argument("src", type=Path)
    ap.add_argument("dst", type=Path, nargs="?")
    args = ap.parse_args()
    if args.verify_only:
        verify_hive(args.src, expected_val=1)
    else:
        if args.dst is None:
            ap.error("output hive path required")
        patch_hive(args.src, args.dst)

if __name__ == "__main__":
    main()
