#!/usr/bin/env python3
r"""
enable_device_portal_hive.py — Zero-growth offline delta-patcher for W10M SYSTEM & SOFTWARE
hives to enable (or cleanly disable/rollback) Windows Device Portal (WebManagement.exe) over
IpOverUsb loopback (127.0.0.1:10080 -> 127.0.0.1:80) for safe live AppX uninstallation via
Microsoft's official Windows.Management.Deployment.PackageManager API.

Binary-verified targets (from MainOS\Windows\System32\WebManagement.exe 10.0.14393.953):
  SYSTEM hive:
    - ControlSet001\Services\WebManagement\Start = 2 (Auto) [disable/rollback: 4 (Disabled)]
    - Asserts HP bloat services remain DISABLED (Start=4):
        HPOEMNativeService, SystemHPToolSvc, hpiris
    - Leaves Realtek USB Ethernet NIC driver (rtuarm32w10hp, Start=3) untouched.

  SOFTWARE hive:
    - Microsoft\Windows\CurrentVersion\WebManagement\Core\uninstallPolicies = 0
        (stock 14 = 0b1110; bit 3 at VA 0x46df1e blocks NoUninstallFromStart apps like
         HPDisplayTools, HPEmergencyCall, HPSettings; setting 0 lifts WebManagement's gate!)
        [disable/rollback: 14]
    - Microsoft\Windows\CurrentVersion\WebManagement\Service (read at VA 0x448e44):
        HttpPort             = 80   (matches host IpOverUsbSvc [Web] 127.0.0.1:10080 -> 80)
        HttpsPort            = 443
        EncryptionMode       = 2    (-ClearLoopbackAndSSL, VA 0x44e32a)
        ProtectionMode       = 0    (no PIN/CSRF on USB loopback, VA 0x448fea)
        RequireDevUnlock     = 0    (VA 0x448f22)
        UseDefaultAuthorizer = 0    (VA 0x449078)
        UseDynamicPorts      = 0    (VA 0x4490a4)
    - Microsoft\Windows\CurrentVersion\WebManagement\Authentication
      (read by WebManagement.Authentication.dll at VA 0x100090be..0x10009110):
        Disabled               = 1  (sets m_AuthEnabled=0 at [this+0x24], bypassing PIN,
                                     Cookies, and 307 /authenticate.htm at VA 0x100092bc!)
                                    [disable/rollback: 0]
        DisableLockScreenCheck = 1  (sets m_CheckLockScreen=0 at [this+0x25], bypassing
                                     /unlock.htm lockscreen gate!) [disable/rollback: 0]
    - Microsoft\Windows\CurrentVersion\AppModelUnlock:
        AllowDevelopmentWithoutDevLicense = 1  [disable/rollback: 0]
        AllowAllTrustedApps               = 1  [disable/rollback: 0]

Zero-growth guarantee:
  Uses hivedit.py in-place free-cell allocation. Output file sizes MUST equal input file sizes
  byte-for-byte (safe for NTFS inode-preserving `cat >` staging in TWRP).
"""
import argparse
import hashlib
import os
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, __import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
import hivedit
from Registry import Registry

SYSTEM_WM_PATH = r"ControlSet001\Services\WebManagement"
SYSTEM_HP_DISABLED = [
    r"ControlSet001\Services\HPOEMNativeService",
    r"ControlSet001\Services\SystemHPToolSvc",
    r"ControlSet001\Services\hpiris",
]
SYSTEM_KEEP_DRIVERS = [
    (r"ControlSet001\Services\rtuarm32w10hp", 3),
]

SW_CORE_PATH = r"Microsoft\Windows\CurrentVersion\WebManagement\Core"
SW_SVC_PATH = r"Microsoft\Windows\CurrentVersion\WebManagement\Service"
SW_AUTH_PATH = r"Microsoft\Windows\CurrentVersion\WebManagement\Authentication"
SW_UNLOCK_PATH = r"Microsoft\Windows\CurrentVersion\AppModelUnlock"

SW_SERVICE_ENABLE = [
    ("HttpPort", 80),
    ("HttpsPort", 443),
    ("EncryptionMode", 2),
    ("ProtectionMode", 0),
    ("RequireDevUnlock", 0),
    ("UseDefaultAuthorizer", 0),
    ("UseDynamicPorts", 0),
]

SW_SERVICE_DISABLE = [
    ("HttpPort", 80),
    ("HttpsPort", 443),
    ("EncryptionMode", 3),   # -SSLOnly
    ("ProtectionMode", 3),   # Full auth + CSRF
    ("RequireDevUnlock", 1),
    ("UseDefaultAuthorizer", 1),
    ("UseDynamicPorts", 0),
]


def regf_check(path: Path):
    data = path.read_bytes()
    if data[:4] != b"regf":
        raise AssertionError(f"{path}: bad regf magic {data[:4]!r}")
    seq1, seq2 = struct.unpack_from("<II", data, 4)
    if seq1 != seq2:
        raise AssertionError(f"{path}: dirty sequence numbers {seq1} != {seq2}")
    chk = 0
    for i in range(0, 508, 4):
        chk ^= struct.unpack_from("<I", data, i)[0]
    if chk == 0:
        chk = 1
    elif chk == 0xFFFFFFFF:
        chk = 0xFFFFFFFE
    stored = struct.unpack_from("<I", data, 508)[0]
    if chk != stored:
        raise AssertionError(f"{path}: regf checksum mismatch {chk:#x} != {stored:#x}")
    return len(data), seq1, hashlib.sha256(data).hexdigest()


def ensure_key_path(hive: hivedit.Hive, key_path: str):
    nk = hive.root
    for part in key_path.split("\\"):
        nxt = hive.child(nk, part)
        if nxt is None:
            nxt = hive.add_key(nk, part)
        nk = nxt
    return nk


def read_dword(reg: Registry.Registry, key_path: str, val_name: str):
    try:
        k = reg.open(key_path)
    except Exception:
        return None
    for v in k.values():
        if v.name().lower() == val_name.lower():
            return v.value()
    return None


def patch_system(src: Path, dst: Path, disable: bool):
    shutil.copyfile(src, dst)
    target_start = 4 if disable else 2
    reg = Registry.Registry(str(dst))
    cur = read_dword(reg, SYSTEM_WM_PATH, "Start")
    if cur is None:
        raise RuntimeError(f"Missing {SYSTEM_WM_PATH}\\Start in {src}")
    if cur != target_start:
        h = hivedit.Hive(str(dst))
        nk = ensure_key_path(h, SYSTEM_WM_PATH)
        h.set_value(nk, "Start", hivedit.REG_DWORD, struct.pack("<I", target_start))
        h.finish()
        return True
    return False


def verify_system(path: Path, orig_size: int, disable: bool):
    sz, seq, sha = regf_check(path)
    if sz != orig_size:
        raise AssertionError(f"SYSTEM hive grew: {sz} != {orig_size}")
    reg = Registry.Registry(str(path))
    exp_start = 4 if disable else 2
    got_start = read_dword(reg, SYSTEM_WM_PATH, "Start")
    if got_start != exp_start:
        raise AssertionError(f"SYSTEM WebManagement\\Start={got_start}, expected {exp_start}")
    hp_states = {}
    for svc in SYSTEM_HP_DISABLED:
        val = read_dword(reg, svc, "Start")
        if val != 4:
            raise AssertionError(f"Expected HP service {svc}\\Start==4 (disabled), got {val}")
        hp_states[svc.split("\\")[-1]] = val
    keep_states = {}
    for svc, exp in SYSTEM_KEEP_DRIVERS:
        val = read_dword(reg, svc, "Start")
        if val != exp:
            raise AssertionError(f"Unexpected driver {svc}\\Start={val} (expected {exp})")
        keep_states[svc.split("\\")[-1]] = val
    return {
        "size": sz,
        "zero_growth": sz == orig_size,
        "seq": seq,
        "sha256": sha,
        "WebManagement_Start": got_start,
        "hp_services_disabled": hp_states,
        "preserved_drivers": keep_states,
    }


def patch_software(src: Path, dst: Path, disable: bool):
    shutil.copyfile(src, dst)
    exp_policies = 14 if disable else 0
    svc_vals = SW_SERVICE_DISABLE if disable else SW_SERVICE_ENABLE
    auth_vals = [
        ("Disabled", 0 if disable else 1),
        ("DisableLockScreenCheck", 0 if disable else 1),
    ]
    unlock_vals = [
        ("AllowDevelopmentWithoutDevLicense", 0 if disable else 1),
        ("AllowAllTrustedApps", 0 if disable else 1),
    ]

    reg = Registry.Registry(str(dst))
    changes = []
    if read_dword(reg, SW_CORE_PATH, "uninstallPolicies") != exp_policies:
        changes.append((SW_CORE_PATH, "uninstallPolicies", exp_policies))
    for name, val in svc_vals:
        if read_dword(reg, SW_SVC_PATH, name) != val:
            changes.append((SW_SVC_PATH, name, val))
    for name, val in auth_vals:
        if read_dword(reg, SW_AUTH_PATH, name) != val:
            changes.append((SW_AUTH_PATH, name, val))
    for name, val in unlock_vals:
        if read_dword(reg, SW_UNLOCK_PATH, name) != val:
            changes.append((SW_UNLOCK_PATH, name, val))

    if not changes:
        return False

    h = hivedit.Hive(str(dst))
    cache = {}
    for kpath, vname, vval in changes:
        if kpath not in cache:
            cache[kpath] = ensure_key_path(h, kpath)
        h.set_value(cache[kpath], vname, hivedit.REG_DWORD, struct.pack("<I", vval & 0xFFFFFFFF))
    h.finish()
    return True


def verify_software(path: Path, orig_size: int, disable: bool):
    sz, seq, sha = regf_check(path)
    if sz != orig_size:
        raise AssertionError(f"SOFTWARE hive grew: {sz} != {orig_size}")
    reg = Registry.Registry(str(path))
    exp_policies = 14 if disable else 0
    svc_vals = SW_SERVICE_DISABLE if disable else SW_SERVICE_ENABLE
    auth_vals = [
        ("Disabled", 0 if disable else 1),
        ("DisableLockScreenCheck", 0 if disable else 1),
    ]
    unlock_vals = [
        ("AllowDevelopmentWithoutDevLicense", 0 if disable else 1),
        ("AllowAllTrustedApps", 0 if disable else 1),
    ]

    got_pol = read_dword(reg, SW_CORE_PATH, "uninstallPolicies")
    if got_pol != exp_policies:
        raise AssertionError(f"uninstallPolicies={got_pol}, expected {exp_policies}")
    got_svc = {}
    for name, exp in svc_vals:
        got = read_dword(reg, SW_SVC_PATH, name)
        if got != exp:
            raise AssertionError(f"WebManagement\\Service\\{name}={got}, expected {exp}")
        got_svc[name] = got
    got_auth = {}
    for name, exp in auth_vals:
        got = read_dword(reg, SW_AUTH_PATH, name)
        if got != exp:
            raise AssertionError(f"WebManagement\\Authentication\\{name}={got}, expected {exp}")
        got_auth[name] = got
    got_unlock = {}
    for name, exp in unlock_vals:
        got = read_dword(reg, SW_UNLOCK_PATH, name)
        if got != exp:
            raise AssertionError(f"AppModelUnlock\\{name}={got}, expected {exp}")
        got_unlock[name] = got

    return {
        "size": sz,
        "zero_growth": sz == orig_size,
        "seq": seq,
        "sha256": sha,
        "uninstallPolicies": got_pol,
        "Service": got_svc,
        "Authentication": got_auth,
        "AppModelUnlock": got_unlock,
    }


def main():
    ap = argparse.ArgumentParser(description="Zero-growth offline W10M Device Portal hive patcher")
    ap.add_argument("--system-in", type=Path, help="Input replayed SYSTEM hive")
    ap.add_argument("--system-out", type=Path, help="Output patched SYSTEM hive")
    ap.add_argument("--software-in", type=Path, help="Input replayed SOFTWARE hive")
    ap.add_argument("--software-out", type=Path, help="Output patched SOFTWARE hive")
    ap.add_argument("--disable", action="store_true", help="Restore WebManagement Start=4 and hardened policies")
    ap.add_argument("--check-idempotent", action="store_true", help="Verify 2-pass idempotency")
    args = ap.parse_args()

    if not args.system_in and not args.software_in:
        ap.error("Provide at least one of --system-in/--system-out or --software-in/--software-out")

    mode = "DISABLE/ROLLBACK" if args.disable else "ENABLE"
    print(f"=== enable_device_portal_hive.py [{mode}] ===")

    if args.system_in:
        if not args.system_out:
            ap.error("--system-out is required with --system-in")
        orig_sz, orig_seq, _ = regf_check(args.system_in)
        changed = patch_system(args.system_in, args.system_out, args.disable)
        res1 = verify_system(args.system_out, orig_sz, args.disable)
        print(f"SYSTEM PASS 1: changed={changed} size={res1['size']} (zero_growth={res1['zero_growth']}) seq={orig_seq}->{res1['seq']} sha256={res1['sha256']}")
        print(f"  WebManagement\\Start={res1['WebManagement_Start']} hp_disabled={res1['hp_services_disabled']} preserved={res1['preserved_drivers']}")
        if args.check_idempotent:
            p2 = Path(str(args.system_out) + ".pass2")
            changed2 = patch_system(args.system_out, p2, args.disable)
            res2 = verify_system(p2, orig_sz, args.disable)
            os.remove(p2)
            assert not changed2 and res2["sha256"] == res1["sha256"], "SYSTEM 2-pass idempotency failed"
            print("SYSTEM PASS 2 (idempotent): changed=False sha256 identical OK")

    if args.software_in:
        if not args.software_out:
            ap.error("--software-out is required with --software-in")
        orig_sz, orig_seq, _ = regf_check(args.software_in)
        changed = patch_software(args.software_in, args.software_out, args.disable)
        res1 = verify_software(args.software_out, orig_sz, args.disable)
        print(f"SOFTWARE PASS 1: changed={changed} size={res1['size']} (zero_growth={res1['zero_growth']}) seq={orig_seq}->{res1['seq']} sha256={res1['sha256']}")
        print(f"  uninstallPolicies={res1['uninstallPolicies']} Service={res1['Service']} Auth={res1['Authentication']} AppModelUnlock={res1['AppModelUnlock']}")
        if args.check_idempotent:
            p2 = Path(str(args.software_out) + ".pass2")
            changed2 = patch_software(args.software_out, p2, args.disable)
            res2 = verify_software(p2, orig_sz, args.disable)
            os.remove(p2)
            assert not changed2 and res2["sha256"] == res1["sha256"], "SOFTWARE 2-pass idempotency failed"
            print("SOFTWARE PASS 2 (idempotent): changed=False sha256 identical OK")


if __name__ == "__main__":
    main()
