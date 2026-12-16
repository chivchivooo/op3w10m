#!/usr/bin/env python3
"""
stage_op3batt_hive.py — Offline SYSTEM hive patcher & verifier for op3batt.sys
(OnePlus 3 W10M native ARM32 WDM Battery Miniclass Driver, ROOT\OP3BATT\0000).

Registers:
  - ControlSet001\Services\op3batt       (Type=1, Start=3, ErrorControl=1, ImagePath)
  - ControlSet001\Enum\ROOT\OP3BATT\0000 (HardwareID=ROOT\OP3BATT, Service=op3batt,
                                          ClassGUID={72631e54-78a4-11d0-bcf7-00aa00b7b32a})

Uses repo hivedit.Hive (cells placed in existing free space; file never grows).
Zero boot.img / DSDT changes required!

Usage:
  python stage_op3batt_hive.py patch  <in_SYSTEM> <out_SYSTEM>
  python stage_op3batt_hive.py verify <SYSTEM>
"""
import hashlib
import shutil
import struct
import sys
from pathlib import Path

HIVE_TOOLS = Path(__import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
if str(HIVE_TOOLS) not in sys.path:
    sys.path.insert(0, str(HIVE_TOOLS))

from hivedit import Hive, REG_DWORD, REG_SZ  # noqa: E402
from Registry import Registry  # noqa: E402

REG_EXPAND_SZ = 2
REG_MULTI_SZ = 7
BS = chr(92)

BATTERY_CLASS_GUID = "{72631e54-78a4-11d0-bcf7-00aa00b7b32a}"
CONTAINER_ID_ROOT = "{00000000-0000-0000-FFFF-FFFFFFFFFFFF}"
IMAGE_PATH = r"\SystemRoot\System32\Drivers\op3batt.sys"


def ensure_key(h: Hive, key_path: str):
    nk = h.root
    for part in key_path.split(BS):
        c = h.child(nk, part)
        nk = c if c is not None else h.add_key(nk, part)
    return nk


def reg_dword(v: int):
    return REG_DWORD, struct.pack("<I", v)


def reg_sz(v: str):
    return REG_SZ, (v + "\0").encode("utf-16le")


def reg_expand_sz(v: str):
    return REG_EXPAND_SZ, (v + "\0").encode("utf-16le")


def reg_multi_sz(items):
    raw = "".join(s + "\0" for s in items) + "\0"
    return REG_MULTI_SZ, raw.encode("utf-16le")


def verify_regf_header(hive_path: Path):
    hdr = hive_path.read_bytes()[:4096]
    assert hdr[:4] == b"regf", f"{hive_path}: bad regf magic {hdr[:4]!r}"
    seq1, seq2 = struct.unpack_from("<II", hdr, 4)
    assert seq1 == seq2, f"{hive_path}: dirty hive seq1={seq1} != seq2={seq2}"
    stored_csum = struct.unpack_from("<I", hdr, 508)[0]
    x = 0
    for i in range(0, 508, 4):
        x ^= struct.unpack_from("<I", hdr, i)[0]
    if x == 0xFFFFFFFF:
        x = 0xFFFFFFFE
    elif x == 0:
        x = 1
    assert stored_csum == x, f"{hive_path}: regf checksum mismatch stored=0x{stored_csum:08x} calc=0x{x:08x}"
    return seq1, stored_csum


def verify_hive(hive_path: Path):
    seq, csum = verify_regf_header(hive_path)
    reg = Registry.Registry(str(hive_path))

    svc = reg.open(r"ControlSet001\Services\op3batt")
    assert svc.value("Type").value() == 1
    assert svc.value("Start").value() == 3
    assert svc.value("ErrorControl").value() == 1
    assert svc.value("ImagePath").value() == IMAGE_PATH
    assert svc.value("ImagePath").value_type() == REG_EXPAND_SZ
    assert svc.value("DisplayName").value() == "OnePlus 3 BQ27541 Battery Miniclass Driver"

    en = reg.open(r"ControlSet001\Enum\ROOT\OP3BATT\0000")
    hwids = [s for s in en.value("HardwareID").value() if s]
    assert hwids == [r"ROOT\OP3BATT"], f"Unexpected HardwareID: {hwids}"
    assert en.value("HardwareID").value_type() == REG_MULTI_SZ
    assert en.value("Service").value() == "op3batt"
    assert en.value("ClassGUID").value() == BATTERY_CLASS_GUID
    assert en.value("ConfigFlags").value() == 0
    assert en.value("Capabilities").value() == 0
    assert en.value("DeviceDesc").value() == "OnePlus 3 BQ27541 Battery"
    assert en.value("Mfg").value() == "OnePlus"
    assert en.value("ContainerID").value() == CONTAINER_ID_ROOT

    # Confirm pre-existing critical devices & Battery class remain completely intact
    cls = reg.open(rf"ControlSet001\Control\Class\{BATTERY_CLASS_GUID}")
    assert cls.value("Class").value() == "Battery"
    assert reg.open(r"ControlSet001\Services\op3touch").value("Start").value() == 3
    assert reg.open(r"ControlSet001\Services\Battfltr").value("Start").value() == 3

    sha = hashlib.sha256(hive_path.read_bytes()).hexdigest()
    print(f"[PASS] Verified {hive_path}: regf seq={seq} csum=0x{csum:08x} size={hive_path.stat().st_size} sha256={sha}")
    return True


def patch_hive(in_path: Path, out_path: Path):
    assert in_path.is_file(), f"Missing input hive: {in_path}"
    in_seq, _ = verify_regf_header(in_path)
    orig_size = in_path.stat().st_size

    if in_path.resolve() != out_path.resolve():
        shutil.copy2(in_path, out_path)

    h = Hive(str(out_path))
    svc = ensure_key(h, BS.join(["ControlSet001", "Services", "op3batt"]))
    h.set_value(svc, "Type", *reg_dword(1))
    h.set_value(svc, "Start", *reg_dword(3))
    h.set_value(svc, "ErrorControl", *reg_dword(1))
    h.set_value(svc, "ImagePath", *reg_expand_sz(IMAGE_PATH))
    h.set_value(svc, "DisplayName", *reg_sz("OnePlus 3 BQ27541 Battery Miniclass Driver"))

    en = ensure_key(h, BS.join(["ControlSet001", "Enum", "ROOT", "OP3BATT", "0000"]))
    h.set_value(en, "HardwareID", *reg_multi_sz([r"ROOT\OP3BATT"]))
    h.set_value(en, "Service", *reg_sz("op3batt"))
    h.set_value(en, "ClassGUID", *reg_sz(BATTERY_CLASS_GUID))
    h.set_value(en, "ConfigFlags", *reg_dword(0))
    h.set_value(en, "Capabilities", *reg_dword(0))
    h.set_value(en, "DeviceDesc", *reg_sz("OnePlus 3 BQ27541 Battery"))
    h.set_value(en, "Mfg", *reg_sz("OnePlus"))
    h.set_value(en, "ContainerID", *reg_sz(CONTAINER_ID_ROOT))

    h.finish()
    new_size = out_path.stat().st_size
    assert new_size == orig_size, f"Hive grew unexpectedly: {orig_size} -> {new_size}"
    print(f"[INFO] Patched {out_path} (in_seq={in_seq}, size={new_size} bytes unchanged)")
    verify_hive(out_path)


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "patch":
        patch_hive(Path(sys.argv[2]), Path(sys.argv[3]))
    elif len(sys.argv) == 3 and sys.argv[1] == "verify":
        verify_hive(Path(sys.argv[2]))
    else:
        print("Usage:\n  stage_op3batt_hive.py patch <in_SYSTEM> <out_SYSTEM>\n  stage_op3batt_hive.py verify <SYSTEM>", file=sys.stderr)
        sys.exit(2)


if __name__ == "__main__":
    main()
