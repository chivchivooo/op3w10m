#!/usr/bin/env python3
r"""
stage_cpu_pstates_hive.py — Offline zero-churn, zero-growth, 0-byte in-place
SYSTEM hive patcher to safely enable Kryo CPU P-States (DVFS) on OnePlus 3
while locking ALL deep CPU/L2/M4M/XO idle power-collapse states strictly OFF.

Binary proof in qcpep8996.sys (HP Elite x3 W10M 14393.953):
  1. EnableProcessorManagement (enum 0x0a @ 0x552956):
       0 -> PoFxRegisterPluginEx receives AcceptProcessorNotification=NULL.
       1 -> Registers AcceptProcessorNotification=0x4328fc.
  2. DisablePCE (enum 0x28 @ 0x54dcfa):
       1 -> *(uint8_t*)0x4e666c = 0 -> PPM_QUERY_CAPABILITIES (0x432a24) sets
            PerformanceStatesSupported = 0 EVEN IF EnableProcessorManagement=1.
       0 -> *(uint8_t*)0x4e666c = 1 -> calls PceInitProcessor (0x41e9b0) and
            sets PerformanceStatesSupported = 1 (HMSS APC open-loop clocks).
  3. CRITICAL MSM8996 v3.1 idle-disable bitmasks (0x401edc..0x401f02 ->
     table_10 @ 0x4e2568, force_all=0 -> strict per-bit mask @ 0x411f88..0x412104):
       - DisableCpuVdd (0x17): mask 0x0F = K* C4* (CPUs 0..3), mask 0xF0 = K* C4_HYP.
         Run 131 had 0x01 (ONLY CPU0 C4*!). MUST be 0xFF (255) to disable C4*+C4_HYP on ALL CPUs!
       - DisableL2Ret (0x1a): mask 0x01 = L2_Power D3, mask 0x02 = L2_Perf D3.
         Run 131 had 0x01 (ONLY Silver L2!). MUST be 0x03 (3) for BOTH clusters!
       - DisableL2Collapse (0x19): mask 0x01 = L2_Power D4, mask 0x02 = L2_Perf D4.
         Run 131 had 0x01 (ONLY Silver L2!). MUST be 0x03 (3) for BOTH clusters!
       - DisableCCI (0x1c): mask 0x02 = M4M M2, 0x04 = M3, 0x08 = M3+RPM.
         Run 131 had 0x01 (MATCHED NONE!). MUST be 0x0F (15) to disable all M4M states!
  4. All other safety locks asserted strictly intact:
       DisableCpuRet=0xFF, DisableL2GDHS=0x03, DisableCXO=0x01, DisableVddMin=0x01,
       DisableIdleCallbacks=0x01, DisableCoreRotation=0x01 (ParkingSupported=0 @ 0x432ad6),
       DisableAVS=0x01, CprFlags=0x00, EnableBugcheck=0x00, DisableBWMonBusDCVS=0x01,
       DisableOfflineNotification=0x01, DisablePhaseScaling=0x01,
       DisableTransientResponse=0x01, EnableCVSThermalPerfSelection=0x01.

All 6 modified values ALREADY exist as inline 4-byte REG_DWORDs under
ControlSet001\Services\qcpep\Parameters -> 0 bytes allocated, 0 bytes freed,
0 bytes hive growth, exact NTFS file size preserved, 2-pass bit-identical!
"""
import argparse
import hashlib
import os
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, __import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
from hivedit import Hive, BASE, REG_DWORD

QCPEP_PARAMS_PATH = ["ControlSet001", "Services", "qcpep", "Parameters"]

# Target DWORD values for safe Kryo P-States (C1 WFI-only idle, zero deep PC/retention/M4M/XO)
TARGET_PSTATES_ON = {
    "EnableProcessorManagement": 1,
    "DisablePCE": 0,
    "DisableCpuVdd": 0xFF,      # 255: disables K* C4* (0x0F) + C4_HYP (0xF0) on all 4 CPUs
    "DisableL2Collapse": 0x03,  # 3: disables D4 on L2_Power (0x01) + L2_Perf (0x02)
    "DisableL2Ret": 0x03,       # 3: disables D3 on L2_Power (0x01) + L2_Perf (0x02)
    "DisableCCI": 0x0F,         # 15: disables M4M M2 (0x02) + M3 (0x04) + M3+RPM (0x08)
}

# Safe rollback (disables P-states again while retaining hardened idle bitmasks)
TARGET_PSTATES_OFF = {
    "EnableProcessorManagement": 0,
    "DisablePCE": 1,
    "DisableCpuVdd": 0xFF,
    "DisableL2Collapse": 0x03,
    "DisableL2Ret": 0x03,
    "DisableCCI": 0x0F,
}

# Exact Run 130/131 stock OP3 values (for exact bit-revert testing)
TARGET_PSTATES_REVERT_R131 = {
    "EnableProcessorManagement": 0,
    "DisablePCE": 1,
    "DisableCpuVdd": 1,
    "DisableL2Collapse": 1,
    "DisableL2Ret": 1,
    "DisableCCI": 1,
}

# Safety locks that MUST already be present and intact in the hive
REQUIRED_SAFETY_LOCKS = {
    "DisableCpuRet": 0xFF,
    "DisableL2GDHS": 0x03,
    "DisableCXO": 0x01,
    "DisableVddMin": 0x01,
    "DisableIdleCallbacks": 0x01,
    "DisableCoreRotation": 0x01,
    "DisableAVS": 0x01,
    "CprFlags": 0x00,
    "EnableBugcheck": 0x00,
    "DisableBWMonBusDCVS": 0x01,
    "DisableOfflineNotification": 0x01,
    "DisablePhaseScaling": 0x01,
    "DisableTransientResponse": 0x01,
    "EnableCVSThermalPerfSelection": 0x01,
}


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_regf_checksum(path):
    with open(path, "rb") as f:
        hdr = f.read(512)
    assert hdr[:4] == b"regf", "Missing regf signature"
    words = struct.unpack("<127I", hdr[:508])
    x = 0
    for w in words:
        x ^= w
    if x == 0xFFFFFFFF:
        x = 0xFFFFFFFE
    elif x == 0:
        x = 1
    stored = struct.unpack_from("<I", hdr, 508)[0]
    assert x == stored, f"regf checksum mismatch: calc=0x{x:08x} stored=0x{stored:08x}"
    return stored


def _find_vk(h, nk, name):
    cnt = h.u32(nk, 0x24)
    if cnt == 0:
        return None
    lst = h.u32(nk, 0x28)
    target = name.upper()
    for i in range(cnt):
        v = h.u32(lst, 4 * i)
        c = h.cell(v)
        nlen = h.u16(v, 2)
        flags = h.u16(v, 0x10)
        raw_nm = bytes(h.d[c + 0x14:c + 0x14 + nlen])
        nm = raw_nm.decode("latin-1") if (flags & 1) else raw_nm.decode("utf-16le")
        if nm.upper() == target:
            return v
    return None


def _get_dword(h, nk, name):
    v = _find_vk(h, nk, name)
    if v is None:
        raise KeyError(f"Missing required value {name} under Services\\qcpep\\Parameters")
    dlen = h.u32(v, 4)
    vtype = h.u32(v, 0xC)
    if vtype != REG_DWORD:
        raise TypeError(f"{name} is type {vtype}, expected REG_DWORD ({REG_DWORD})")
    if not (dlen & 0x80000000) or (dlen & 0x7FFFFFFF) != 4:
        raise ValueError(f"{name} is not an inline 4-byte DWORD (dlen=0x{dlen:08x})")
    return v, h.u32(v, 8)


def _count_free_bytes(h):
    total = 0
    off = 0
    end = len(h.d) - BASE
    while off < end:
        hdr = struct.unpack_from("<I", h.d, BASE + off)[0]
        if hdr == 0x6E696268:  # 'hbin'
            hbin_sz = struct.unpack_from("<I", h.d, BASE + off + 8)[0]
            pos = off + 0x20
            hbin_end = off + hbin_sz
            while pos < hbin_end:
                csz = struct.unpack_from("<i", h.d, BASE + pos)[0]
                if csz == 0:
                    break
                if csz > 0:
                    total += csz
                pos += abs(csz)
            off += hbin_sz
        else:
            break
    return total


def patch_hive(in_path, out_path, target_map):
    orig_size = os.path.getsize(in_path)
    shutil.copyfile(in_path, out_path)
    h = Hive(out_path)
    free_before = _count_free_bytes(h)

    nk = h.root
    for part in QCPEP_PARAMS_PATH:
        nk = h.child(nk, part)
        if nk is None:
            break
    if nk is None:
        raise RuntimeError(r"Key ControlSet001\Services\qcpep\Parameters not found")

    # 1. Assert every required safety lock is already present and set to the safe value
    for name, expected in REQUIRED_SAFETY_LOCKS.items():
        _, cur = _get_dword(h, nk, name)
        if cur != expected:
            raise RuntimeError(
                f"SAFETY LOCK MISMATCH: {name}=0x{cur:x}, expected 0x{expected:x} — refusing to patch!"
            )

    # 2. Perform strictly in-place 0-byte inline DWORD updates
    changes = []
    for name, new_val in target_map.items():
        vk, old_val = _get_dword(h, nk, name)
        if old_val != new_val:
            h.w32(vk, 8, new_val)
            changes.append((name, old_val, new_val))

    free_after = _count_free_bytes(h)
    assert free_before == free_after, f"Unexpected free-space delta: {free_before} -> {free_after}"

    if changes:
        h.finish()
    new_size = os.path.getsize(out_path)
    assert new_size == orig_size, f"Hive size changed: {orig_size} -> {new_size}"
    cksum = verify_regf_checksum(out_path)

    # 3. Independent readback via python-registry (if available)
    readback_ok = False
    try:
        from Registry import Registry
        reg = Registry.Registry(out_path)
        k = reg.open(r"ControlSet001\Services\qcpep\Parameters")
        vals = {v.name(): v.value() for v in k.values()}
        for name, expected in {**REQUIRED_SAFETY_LOCKS, **target_map}.items():
            assert vals.get(name) == expected, f"python-registry readback mismatch on {name}: {vals.get(name)} != {expected}"
        readback_ok = True
    except ImportError:
        pass

    return {
        "orig_size": orig_size,
        "new_size": new_size,
        "free_before": free_before,
        "free_after": free_after,
        "changes": changes,
        "regf_checksum": cksum,
        "sha256": sha256_file(out_path),
        "python_registry_verified": readback_ok,
    }


def main():
    ap = argparse.ArgumentParser(description="Zero-churn 0-byte in-place Kryo CPU P-States SYSTEM hive patcher")
    ap.add_argument("input_hive", help="Input SYSTEM.replayed hive path")
    ap.add_argument("output_hive", help="Output patched SYSTEM hive path")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--revert", action="store_true", help="Disable P-states while keeping hardened idle bitmasks")
    mode.add_argument("--revert-r131", action="store_true", help="Restore exact Run 131 values")
    ap.add_argument("--verify-idempotent", action="store_true", help="Run pass-2 check proving bit-identical idempotency")
    args = ap.parse_args()

    if args.revert:
        target = TARGET_PSTATES_OFF
        label = "REVERT (P-States OFF, idle masks hardened)"
    elif args.revert_r131:
        target = TARGET_PSTATES_REVERT_R131
        label = "REVERT-R131 (exact Run 131 values)"
    else:
        target = TARGET_PSTATES_ON
        label = "ENABLE (Kryo P-States ON, all deep idle masks locked OFF)"

    res1 = patch_hive(args.input_hive, args.output_hive, target)
    print(f"=== stage_cpu_pstates_hive.py [{label}] ===")
    print(f"  Input : {args.input_hive} ({res1['orig_size']} B, sha256={sha256_file(args.input_hive)})")
    print(f"  Output: {args.output_hive} ({res1['new_size']} B, sha256={res1['sha256']})")
    print(f"  Hive growth      : {res1['new_size'] - res1['orig_size']} B (free bytes: {res1['free_before']} -> {res1['free_after']}, delta=0 B)")
    print(f"  regf checksum    : 0x{res1['regf_checksum']:08x} (VALID)")
    print(f"  python-registry  : {'VERIFIED' if res1['python_registry_verified'] else 'skipped (module not installed)'}")
    print(f"  Safety locks     : {len(REQUIRED_SAFETY_LOCKS)}/{len(REQUIRED_SAFETY_LOCKS)} INTACT")
    print(f"  In-place updates : {len(res1['changes'])}")
    for nm, old_v, new_v in res1["changes"]:
        print(f"    {nm:30s}: 0x{old_v:02x} ({old_v}) -> 0x{new_v:02x} ({new_v})")

    if args.verify_idempotent:
        tmp2 = args.output_hive + ".pass2.tmp"
        try:
            res2 = patch_hive(args.output_hive, tmp2, target)
            assert res2["changes"] == [], f"Pass-2 unexpectedly modified values: {res2['changes']}"
            assert res2["sha256"] == res1["sha256"], "Pass-2 SHA-256 diverged!"
            print(f"  Idempotency pass2: BIT-IDENTICAL ({res2['sha256']})")
        finally:
            if os.path.exists(tmp2):
                os.remove(tmp2)

    print("CPU_PSTATES_HIVE_PATCH_OK")


if __name__ == "__main__":
    main()
