"""Patch Platform\\DeviceTargetingInfo in a replayed SYSTEM hive without growing the file.

Usage:
  python patch_device_info.py <SYSTEM.live_replayed> <SYSTEM.branded>
"""
import os
import shutil
import struct
import sys
from pathlib import Path

if os.environ.get("HIVEDIT_DIR"):
    sys.path.insert(0, os.environ["HIVEDIT_DIR"])
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from hivedit import Hive, REG_SZ
from Registry import Registry

UPDATES = {
    "PhoneManufacturerDisplayName": "Oneplus",
    "PhoneModelName": "3",
    "PhoneSupportLink": "Discord: antimonarchist",
    "PhoneSupportPhoneNumber": "GitHub: chivchivooo",
}

def main():
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    shutil.copy2(src, dst)
    orig_size = dst.stat().st_size

    h = Hive(str(dst))
    nk = h.root
    for part in ("Platform", "DeviceTargetingInfo"):
        nk = h.child(nk, part)
        assert nk is not None, f"Missing key part: {part}"

    for name, val in UPDATES.items():
        h.set_value(nk, name, REG_SZ, (val + "\0").encode("utf-16le"))
    h.finish()

    new_size = dst.stat().st_size
    assert new_size == orig_size, f"Hive grew: {orig_size} -> {new_size}"

    raw = dst.read_bytes()
    assert raw[:4] == b"regf"
    seq1, seq2 = struct.unpack_from("<II", raw, 4)
    chk_stored = struct.unpack_from("<I", raw, 0x1FC)[0]
    x = 0
    for (w,) in struct.iter_unpack("<I", raw[:0x1FC]):
        x ^= w
    chk_calc = 1 if x == 0 else 0xFFFFFFFE if x == 0xFFFFFFFF else x
    assert seq1 == seq2 and chk_stored == chk_calc, f"Bad header seq=({seq1},{seq2}) chk={chk_stored:#x}/{chk_calc:#x}"

    reg = Registry.Registry(str(dst))
    k = reg.open(r"Platform\DeviceTargetingInfo")
    for name, expected in UPDATES.items():
        got = k.value(name).value()
        assert got == expected, f"Mismatch {name}: {got!r} != {expected!r}"
        print(f"  OK {name:30s} = {got!r}")

    for kp, vn in [
        (r"ControlSet001\Services\op3touch", "ImagePath"),
        (r"ControlSet001\Services\op3batt", "ImagePath"),
        (r"ControlSet001\Services\op3fpcwbdi", "ImagePath"),
        (r"ControlSet001\Services\WebManagement", "Start"),
        (r"ControlSet001\Services\QCREMOTEFS", "Start"),
    ]:
        val = reg.open(kp).value(vn).value()
        print(f"  SANITY {kp}\\{vn} = {val!r}")

    print(f"VERIFIED OK: size={new_size}, seq={seq1}, checksum=0x{chk_stored:08x}")

if __name__ == "__main__":
    main()
