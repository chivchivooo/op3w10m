#!/usr/bin/env python3
"""
patch_system_urs_role.py — Surgical, zero-structural-churn Windows SYSTEM
registry hive patcher for OnePlus 3 USB Dual-Role (URS0 / QCOM24B6) RoleSwitchMode.

Modifies ONLY ONE existing inline REG_DWORD value in-place (preserving 100% of all
other hive cells, security descriptors, ACLs, op3touch/op3batt/QCAUD/Modem keys):
  ControlSet001\\Control\\usb\\RoleSwitchMode

Valid modes (binary-verified from retail urscx01000.sys 0x13c2c..0x13f00 & 0x1427c..0x1435e):
  - host     (1): Force Host     -> spawns URS\\QCOM24B6&HOST (USBXHCI + QcXhciFilter)
  - function (2): Force Function -> spawns URS\\QCOM24B6&FUNCTION (ufxsynopsys + QcUsbFnSSFilter)
  - auto     (3): Auto (stock)   -> awaits IOCTL_URS_HARDWARE_EVENT (0x002A0014) / rollback

Updates regf primary/secondary sequence numbers identically (seq1 == seq2) and
recomputes the exact 32-bit XOR header checksum at offset 0x1FC. Verifies readback
via python-registry and confirms DualRoleFeatures == 14 stays untouched.

Usage:
  python patch_system_urs_role.py --mode function <input_SYSTEM> <output_SYSTEM>
  python patch_system_urs_role.py --mode host     <input_SYSTEM> <output_SYSTEM>
  python patch_system_urs_role.py --mode auto     <input_SYSTEM> <output_SYSTEM>
  python patch_system_urs_role.py --verify-only --mode function <patched_SYSTEM>
"""
import argparse
import hashlib
import struct
from pathlib import Path
from Registry import Registry

MODE_MAP = {
    "host": 1,
    "function": 2,
    "auto": 3,
}

KEY_PATH = r"ControlSet001\Control\usb"
VAL_NAME = "RoleSwitchMode"


def regf_header_checksum(buf: bytes) -> int:
    csum = 0
    for off in range(0, 0x1FC, 4):
        csum ^= struct.unpack_from("<I", buf, off)[0]
    if csum == 0xFFFFFFFF:
        csum = 0xFFFFFFFE
    elif csum == 0:
        csum = 1
    return csum


def verify_hive(path: Path, expected_val: int) -> None:
    raw = path.read_bytes()
    assert raw[:4] == b"regf", f"{path}: invalid regf magic"
    seq1, seq2 = struct.unpack_from("<II", raw, 4)
    stored_csum = struct.unpack_from("<I", raw, 0x1FC)[0]
    calc_csum = regf_header_checksum(raw)
    assert stored_csum == calc_csum, f"Header checksum mismatch: stored=0x{stored_csum:08X} != calc=0x{calc_csum:08X}"
    assert seq1 == seq2, f"Hive dirty sequence mismatch: seq1={seq1} != seq2={seq2}"

    reg = Registry.Registry(str(path))
    k = reg.open(KEY_PATH)
    v = k.value(VAL_NAME)
    assert v.value_type() == Registry.RegDWord, f"{KEY_PATH}\\{VAL_NAME}: not REG_DWORD"
    got = v.value()
    assert got == expected_val, f"{KEY_PATH}\\{VAL_NAME}: got {got}, expected {expected_val}"
    drf = k.value("DualRoleFeatures").value()
    assert drf == 14, f"Unexpected DualRoleFeatures={drf}"
    print(f"  VERIFY OK: {KEY_PATH}\\{VAL_NAME} = {got} (REG_DWORD), DualRoleFeatures = {drf}")
    print(f"  VERIFY OK: regf seq1==seq2=={seq1}, header checksum=0x{stored_csum:08X}, sha256={hashlib.sha256(raw).hexdigest()}")


def patch_hive(in_path: Path, out_path: Path, target_val: int) -> None:
    orig = in_path.read_bytes()
    assert orig[:4] == b"regf", f"{in_path}: invalid regf magic"
    buf = bytearray(orig)

    reg = Registry.Registry(str(in_path))
    k = reg.open(KEY_PATH)
    v = k.value(VAL_NAME)
    assert v.value_type() == Registry.RegDWord, f"{KEY_PATH}\\{VAL_NAME}: not REG_DWORD"
    vk = v._vkrecord
    vk_off = vk.offset()
    assert buf[vk_off : vk_off + 2] == b"vk", f"Unexpected signature at 0x{vk_off:X}"
    name_len = struct.unpack_from("<H", buf, vk_off + 2)[0]
    data_len = struct.unpack_from("<I", buf, vk_off + 4)[0]
    data_off_val = struct.unpack_from("<I", buf, vk_off + 8)[0]
    val_type = struct.unpack_from("<I", buf, vk_off + 12)[0]
    vk_name = buf[vk_off + 20 : vk_off + 20 + name_len].decode("ascii", "ignore")
    assert vk_name.lower() == VAL_NAME.lower(), f"VK name mismatch at 0x{vk_off:X}: {vk_name!r}"
    assert val_type == 4, f"VK type mismatch at 0x{vk_off:X}: {val_type}"
    assert data_len == 0x80000004, f"Expected inline DWORD (0x80000004) at 0x{vk_off:X}, got 0x{data_len:08X}"
    assert data_off_val in (1, 2, 3, 4), f"Unexpected existing RoleSwitchMode={data_off_val} at 0x{vk_off:X}"

    struct.pack_into("<I", buf, vk_off + 8, target_val)
    print(f"  PATCHED {KEY_PATH}\\{VAL_NAME} @ file+0x{vk_off+8:06X}: {data_off_val} -> {target_val}")

    seq1, seq2 = struct.unpack_from("<II", buf, 4)
    new_seq = (max(seq1, seq2) + 1) & 0xFFFFFFFF
    struct.pack_into("<II", buf, 4, new_seq, new_seq)
    new_csum = regf_header_checksum(bytes(buf))
    struct.pack_into("<I", buf, 0x1FC, new_csum)

    diff_bytes = [i for i in range(len(orig)) if orig[i] != buf[i]]
    allowed = set(range(4, 12)) | set(range(0x1FC, 0x200)) | set(range(vk_off + 8, vk_off + 12))
    unexpected = [i for i in diff_bytes if i not in allowed]
    assert not unexpected, f"Unexpected modified byte offsets: {unexpected[:10]}"

    out_path.write_bytes(bytes(buf))
    print(f"Wrote {out_path} ({len(buf)} B, {len(diff_bytes)} total changed bytes)")
    verify_hive(out_path, expected_val=target_val)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=("host", "function", "auto"), required=True)
    ap.add_argument("--verify-only", action="store_true")
    ap.add_argument("src", type=Path)
    ap.add_argument("dst", type=Path, nargs="?")
    args = ap.parse_args()
    target_val = MODE_MAP[args.mode]
    if args.verify_only:
        verify_hive(args.src, expected_val=target_val)
    else:
        if args.dst is None:
            ap.error("output hive path required")
        patch_hive(args.src, args.dst, target_val)


if __name__ == "__main__":
    main()
