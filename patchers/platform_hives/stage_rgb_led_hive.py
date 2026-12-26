#!/usr/bin/env python3
r"""
stage_rgb_led_hive.py — Offline delta-patcher for W10M SOFTWARE hive to populate
HKLM\SOFTWARE\Microsoft\Shell\Nocontrol\LedAlert on OnePlus 3 (HWN0 / QCOM24A3).

Verified values (from SettingsHandlers_Notifications.dll & EnterpriseExtCsps.dll):
  - LedHwAvailable = 1 (REG_DWORD)         -> unlocks Settings -> Notifications -> Flash LED UI
  - HardwareId     = "ACPI\\QCOM24A3" (SZ) -> matches live HWN0 (qchwnled8996.sys Status=0)
  - InstanceId     = 0 (REG_DWORD)         -> matches ACPI\QCOM24A3\0
  - State          = 2 (REG_DWORD)         -> 0=Off, 1=On, 2=Blink
  - Intensity      = 100 (REG_DWORD)       -> 1..100
  - Period         = 2000 (REG_DWORD)      -> ms
  - Dutycycle      = 60 (REG_DWORD)        -> 1..100%
  - Cyclecount     = 0xFFFFFFFF (REG_DWORD)-> infinite

NOTE: HP Elite x3 W10M 10.0.14393.953 MainOS.img omits the optional Microsoft LedAlert
COM server (CLSID {05E192B7-1E6D-4915-AE32-41F0529550AE} -> {57DEA5AD-6413-4921-A4E3-BC25328DA73D}).
This patch cleanly populates the OS/UI/CSP policy keys; full runtime notification blinking
also requires that inbox COM server binary (or a native HWN0 client via op3_hwn_ioctl_spec.h).
"""
import argparse, hashlib, os, shutil, struct, sys
from pathlib import Path

sys.path.insert(0, __import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
import hivedit
from Registry import Registry

LED_PATH = r"Microsoft\Shell\Nocontrol\LedAlert"
LED_VALUES = [
    ("LedHwAvailable", hivedit.REG_DWORD, 1),
    ("HardwareId",     hivedit.REG_SZ,    r"ACPI\QCOM24A3"),
    ("InstanceId",     hivedit.REG_DWORD, 0),
    ("State",          hivedit.REG_DWORD, 2),
    ("Intensity",      hivedit.REG_DWORD, 100),
    ("Period",         hivedit.REG_DWORD, 2000),
    ("Dutycycle",      hivedit.REG_DWORD, 60),
    ("Cyclecount",     hivedit.REG_DWORD, 0xFFFFFFFF),
]

def regf_check(path):
    data = open(path, "rb").read()
    assert data[:4] == b"regf", "bad regf magic"
    seq1, seq2 = struct.unpack_from("<II", data, 4)
    assert seq1 == seq2, f"dirty seq {seq1} != {seq2}"
    chk = 0
    for i in range(0, 508, 4):
        chk ^= struct.unpack_from("<I", data, i)[0]
    if chk == 0: chk = 1
    elif chk == 0xFFFFFFFF: chk = 0xFFFFFFFE
    stored = struct.unpack_from("<I", data, 508)[0]
    assert chk == stored, f"regf checksum mismatch {chk:#x} != {stored:#x}"
    return len(data), seq1, hashlib.sha256(data).hexdigest()

def patch_hive(src, dst):
    shutil.copyfile(src, dst)
    reg = Registry.Registry(dst)
    k = reg.open(LED_PATH)
    existing = {}
    for v in k.values():
        try: existing[v.name()] = (v.value_type(), v.raw_data())
        except: pass
    todo = []
    for name, rtype, val in LED_VALUES:
        raw = struct.pack("<I", val & 0xFFFFFFFF) if rtype == hivedit.REG_DWORD else (val + "\x00").encode("utf-16le")
        if existing.get(name) != (rtype, raw):
            todo.append((name, rtype, raw))
    if not todo:
        return False
    h = hivedit.Hive(dst)
    nk = h.root
    for part in LED_PATH.split("\\"):
        nk = h.child(nk, part)
        if nk is None:
            raise RuntimeError(f"Expected key {LED_PATH} missing at {part!r} in {src}")
    for name, rtype, raw in todo:
        h.set_value(nk, name, rtype, raw)
    h.finish()
    return True

def verify_hive(path, orig_size):
    sz, seq, sha = regf_check(path)
    assert sz == orig_size, f"hive size changed: {sz} != {orig_size}"
    reg = Registry.Registry(path)
    k = reg.open(LED_PATH)
    got = {v.name(): v.value() for v in k.values()}
    for name, _, expected in LED_VALUES:
        assert name in got, f"missing value {name}"
        assert got[name] == expected, f"mismatch {name}: got {got[name]!r}, expected {expected!r}"
    return sz, seq, sha, got

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--in", dest="inp", required=True, help="Input replayed SOFTWARE hive")
    ap.add_argument("--out", dest="out", required=True, help="Output patched SOFTWARE hive")
    ap.add_argument("--check-idempotent", action="store_true")
    args = ap.parse_args()

    orig_sz, orig_seq, orig_sha = regf_check(args.inp)
    patch_hive(args.inp, args.out)
    sz1, seq1, sha1, got1 = verify_hive(args.out, orig_sz)
    print(f"PASS 1: size={sz1} (unchanged={sz1==orig_sz}) seq={orig_seq}->{seq1} sha256={sha1}")
    print(f"  {LED_PATH}: {got1}")

    if args.check_idempotent:
        tmp2 = args.out + ".pass2"
        patch_hive(args.out, tmp2)
        sz2, seq2, sha2, got2 = verify_hive(tmp2, orig_sz)
        assert got2 == got1 and sz2 == orig_sz, "2-pass idempotency check failed"
        os.remove(tmp2)
        print(f"PASS 2 (idempotent): size={sz2} seq={seq2} values identical OK")

if __name__ == "__main__":
    main()
