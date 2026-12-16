#!/usr/bin/env python3
"""Offline SOFTWARE hive staging script for OnePlus 3 SLPI / SSC Sensors bring-up.

Non-destructively patches a replayed Windows 10 Mobile SOFTWARE hive:
  1. Microsoft\\Windows\\CurrentVersion\\AutoRotation
       Enable          = 1 (REG_DWORD)
       LastOrientation = 0 (REG_DWORD)
       SensorPresent   = 1 (REG_DWORD)
  2. Microsoft\\Windows NT\\CurrentVersion\\WUDF\\Services\\qcSensors\\Parameters
       ConfFile1       = "C:\\Windows\\System32\\qcSensorsDefaults.conf" (REG_SZ)
       ConfFile2       = "" (REG_SZ; clears HP C:\\DPP\\OEM\\ALSCalibration.conf)
       DoubleTapUsage  = 0 (REG_DWORD; OP3 has no HP GPIO 118 DoubleTap)

Uses the repository's hivedit.Hive (in-place free-cell allocation; hive size never grows)
and validates regf magic, seq1 == seq2, header XOR-32 checksum, and readback via
python-registry.
"""

import argparse
import hashlib
import shutil
import struct
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
HIVEDIR = Path(__import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
sys.path.insert(0, str(HIVEDIR))

from hivedit import Hive, REG_DWORD, REG_SZ  # noqa: E402
from Registry import Registry  # noqa: E402

BS = "\\"


def ensure_path(h: Hive, key_path: str):
    nk = h.root
    for part in key_path.split(BS):
        if not part:
            continue
        c = h.child(nk, part)
        nk = c if c is not None else h.add_key(nk, part)
    return nk


def regf_verify(hive_path: Path) -> dict:
    b = hive_path.read_bytes()
    assert len(b) >= 4096, f"Hive too small: {len(b)}"
    assert b[:4] == b"regf", f"Bad regf magic: {b[:4]!r}"
    seq1, seq2 = struct.unpack_from("<II", b, 4)
    assert seq1 == seq2, f"Hive dirty: seq1={seq1} != seq2={seq2}"
    words = struct.unpack_from("<127I", b, 0)
    csum = 0
    for w in words:
        csum ^= w
    if csum == 0:
        csum = 1
    elif csum == 0xFFFFFFFF:
        csum = 0xFFFFFFFE
    stored = struct.unpack_from("<I", b, 0x1FC)[0]
    assert csum == stored, f"Bad regf checksum: calc=0x{csum:08X} stored=0x{stored:08X}"
    return {
        "size": len(b),
        "seq": seq1,
        "checksum": stored,
        "sha256": hashlib.sha256(b).hexdigest(),
    }


def apply_software_edits(hive_path: Path) -> None:
    h = Hive(str(hive_path))
    ar = ensure_path(h, r"Microsoft\Windows\CurrentVersion\AutoRotation")
    h.set_value(ar, "Enable", REG_DWORD, struct.pack("<I", 1))
    h.set_value(ar, "LastOrientation", REG_DWORD, struct.pack("<I", 0))
    h.set_value(ar, "SensorPresent", REG_DWORD, struct.pack("<I", 1))

    qp = ensure_path(h, r"Microsoft\Windows NT\CurrentVersion\WUDF\Services\qcSensors\Parameters")
    conf_path = r"C:\Windows\System32\qcSensorsDefaults.conf"
    h.set_value(qp, "ConfFile1", REG_SZ, (conf_path + "\0").encode("utf-16le"))
    h.set_value(qp, "ConfFile2", REG_SZ, "\0".encode("utf-16le"))
    h.set_value(qp, "DoubleTapUsage", REG_DWORD, struct.pack("<I", 0))
    h.finish()


def verify_software_edits(hive_path: Path, expected_size: int | None = None) -> dict:
    info = regf_verify(hive_path)
    if expected_size is not None:
        assert info["size"] == expected_size, f"Hive grew: {expected_size} -> {info['size']}"

    reg = Registry.Registry(str(hive_path))
    ar = reg.open(r"Microsoft\Windows\CurrentVersion\AutoRotation")
    ar_vals = {v.name(): (v.value_type(), v.value()) for v in ar.values()}
    assert ar_vals["Enable"] == (REG_DWORD, 1), f"Bad AutoRotation\\Enable: {ar_vals.get('Enable')}"
    assert ar_vals["LastOrientation"] == (REG_DWORD, 0), f"Bad LastOrientation: {ar_vals.get('LastOrientation')}"
    assert ar_vals["SensorPresent"] == (REG_DWORD, 1), f"Bad SensorPresent: {ar_vals.get('SensorPresent')}"

    qp = reg.open(r"Microsoft\Windows NT\CurrentVersion\WUDF\Services\qcSensors\Parameters")
    qp_vals = {v.name(): (v.value_type(), v.value()) for v in qp.values()}
    assert qp_vals["ConfFile1"] == (REG_SZ, r"C:\Windows\System32\qcSensorsDefaults.conf"), f"Bad ConfFile1: {qp_vals.get('ConfFile1')}"
    assert qp_vals["ConfFile2"] == (REG_SZ, ""), f"Bad ConfFile2: {qp_vals.get('ConfFile2')}"
    assert qp_vals["DoubleTapUsage"] == (REG_DWORD, 0), f"Bad DoubleTapUsage: {qp_vals.get('DoubleTapUsage')}"
    assert "AlsCalibrationCurve" in qp_vals, "Existing AlsCalibrationCurve unexpectedly missing!"

    info["ar_vals"] = ar_vals
    info["qp_vals"] = {k: (t, (f"BIN({len(v)}B)" if isinstance(v, bytes) else v)) for k, (t, v) in qp_vals.items()}
    return info


def main() -> int:
    ap = argparse.ArgumentParser(description="Stage OP3 sensor settings into offline Windows SOFTWARE hive.")
    ap.add_argument("--in-software", required=True, type=Path, help="Input replayed SOFTWARE hive (read-only)")
    ap.add_argument("--out-software", required=True, type=Path, help="Output patched SOFTWARE hive")
    ap.add_argument("--in-place", action="store_true", help="Allow out-software == in-software")
    ap.add_argument("--verify", action="store_true", help="Verify regf integrity and readback values")
    ap.add_argument("--verify-idempotent", action="store_true", help="Re-apply edits to confirm idempotency")
    args = ap.parse_args()

    in_p = args.in_software.resolve()
    out_p = args.out_software.resolve()
    assert in_p.is_file(), f"Input hive not found: {in_p}"
    if in_p == out_p and not args.in_place:
        raise SystemExit("Refusing to overwrite --in-software without --in-place")

    in_info = regf_verify(in_p)
    out_p.parent.mkdir(parents=True, exist_ok=True)
    if in_p != out_p:
        shutil.copy2(in_p, out_p)

    apply_software_edits(out_p)
    out_info = verify_software_edits(out_p, expected_size=in_info["size"])

    if args.verify_idempotent:
        apply_software_edits(out_p)
        out_info2 = verify_software_edits(out_p, expected_size=in_info["size"])
        assert out_info2["ar_vals"] == out_info["ar_vals"]
        assert out_info2["qp_vals"] == out_info["qp_vals"]

    print("=== stage_sensors_hives.py Verification ===")
    print(f"Input  : {in_p} (size={in_info['size']} B, seq={in_info['seq']}, sha256={in_info['sha256']})")
    print(f"Output : {out_p} (size={out_info['size']} B, seq={out_info['seq']}, csum=0x{out_info['checksum']:08X}, sha256={out_info['sha256']})")
    print(f"AutoRotation : {out_info['ar_vals']}")
    print(f"qcSensors\\Parameters : {out_info['qp_vals']}")
    if args.verify_idempotent:
        print("Idempotency  : PASS (2nd pass preserved exact values, size, regf checksum & seq1==seq2)")
    print("RESULT: SOFTWARE_HIVE_STAGING_VERIFIED_PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
