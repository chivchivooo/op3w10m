#!/usr/bin/env python3
"""
Show the phone as "OnePlus 3" on USB, in MTP and on the network.

Changes ten existing values in the SYSTEM hive. PhoneManufacturer and the model
fields stay "HP Elite x3", because updates and apps depend on them.

Usage: python3 patch_usb_branding.py <SYSTEM.replayed> <SYSTEM.out> [--vid-mode oneplus|ms|keep]
"""
import argparse
import hashlib
import os
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, os.environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
from hivedit import Hive, REG_DWORD, REG_SZ  # noqa: E402
from Registry import Registry  # noqa: E402

VID_MODES = {
    "ms": (0x045E, 0xF0CA),       # Stock W10M USBFN\Default (Microsoft generic W10M composite)
    "oneplus": (0x2A70, 0xF0CA),  # OnePlus VID + non-colliding W10M composite PID
    "keep": (0x03F0, 0x0155),     # Keep HP Elite x3 VID/PID (stale host PnP cache caveat)
}


def sha256_file(p: Path) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def snapshot_hive(path: Path):
    """Full recursive key+value snapshot of a hive for exact diff verification."""
    reg = Registry.Registry(str(path))
    keys = set()
    vals = {}

    def walk(k, prefix):
        keys.add(prefix)
        for v in k.values():
            vp = prefix + "\\" + v.name()
            vals[vp] = (v.value_type(), v.raw_data())
        for sk in k.subkeys():
            walk(sk, prefix + "\\" + sk.name())

    walk(reg.root(), "")
    return keys, vals


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src", type=Path)
    ap.add_argument("dst", type=Path)
    ap.add_argument("--vid-mode", choices=sorted(VID_MODES), default="oneplus")
    args = ap.parse_args()

    src = args.src.resolve()
    dst = args.dst.resolve()
    assert src != dst, "Refusing to overwrite input hive in place"
    assert src.exists(), f"Missing input hive: {src}"

    vid, pid = VID_MODES[args.vid_mode]
    edits = [
        (r"ControlSet001\Control\USBFN", "ManufacturerString", REG_SZ, ("OnePlus\0").encode("utf-16le"), "OnePlus"),
        (r"ControlSet001\Control\USBFN", "ProductString", REG_SZ, ("OnePlus 3\0").encode("utf-16le"), "OnePlus 3"),
        (r"ControlSet001\Control\USBFN", "idVendor", REG_DWORD, struct.pack("<I", vid), vid),
        (r"ControlSet001\Control\USBFN", "idProduct", REG_DWORD, struct.pack("<I", pid), pid),
        (r"Platform\DeviceTargetingInfo", "PhoneFriendlyName", REG_SZ, ("OnePlus 3\0").encode("utf-16le"), "OnePlus 3"),
        (r"Platform\DeviceTargetingInfo", "PhoneManufacturerDisplayName", REG_SZ, ("OnePlus\0").encode("utf-16le"), "OnePlus"),
        (r"ControlSet001\Control\ComputerName\ActiveComputerName", "ComputerName", REG_SZ, ("OnePlus 3\0").encode("utf-16le"), "OnePlus 3"),
        (r"ControlSet001\Control\ComputerName\ComputerName", "ComputerName", REG_SZ, ("OnePlus 3\0").encode("utf-16le"), "OnePlus 3"),
        (r"ControlSet001\Services\Tcpip\Parameters", "Hostname", REG_SZ, ("OnePlus-3\0").encode("utf-16le"), "OnePlus-3"),
        (r"ControlSet001\Services\Tcpip\Parameters", "NV Hostname", REG_SZ, ("OnePlus-3\0").encode("utf-16le"), "OnePlus-3"),
    ]

    src_sha = sha256_file(src)
    orig_raw = src.read_bytes()
    orig_size = len(orig_raw)
    orig_seq1, orig_seq2 = struct.unpack_from("<II", orig_raw, 4)
    orig_bins = struct.unpack_from("<I", orig_raw, 0x28)[0]

    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)

    h = Hive(str(dst))
    for kp, vn, vt, raw_val, _ in edits:
        nk = h.root
        for part in kp.split("\\"):
            nk = h.child(nk, part)
            assert nk is not None, f"Missing existing key component {part!r} in {kp!r}"
        h.set_value(nk, vn, vt, raw_val)
    h.finish()

    new_raw = dst.read_bytes()
    new_size = len(new_raw)
    new_seq1, new_seq2 = struct.unpack_from("<II", new_raw, 4)
    new_bins = struct.unpack_from("<I", new_raw, 0x28)[0]
    chk_stored = struct.unpack_from("<I", new_raw, 0x1FC)[0]
    x = 0
    for (w,) in struct.iter_unpack("<I", new_raw[:0x1FC]):
        x ^= w
    chk_calc = 1 if x == 0 else 0xFFFFFFFE if x == 0xFFFFFFFF else x

    assert new_raw[:4] == b"regf", "Bad regf magic"
    assert new_size == orig_size, f"Hive size grew: {orig_size} -> {new_size}"
    assert new_bins == orig_bins, f"Hive binslen grew: 0x{orig_bins:x} -> 0x{new_bins:x}"
    assert new_seq1 == new_seq2 == max(orig_seq1, orig_seq2) + 1, f"Bad seq ({new_seq1},{new_seq2})"
    assert chk_stored == chk_calc, f"Bad checksum 0x{chk_stored:08x} != 0x{chk_calc:08x}"

    # Full recursive tree diff against original
    k_before, v_before = snapshot_hive(src)
    k_after, v_after = snapshot_hive(dst)
    assert k_before == k_after, f"Key set changed: +{len(k_after-k_before)} -{len(k_before-k_after)}"
    assert set(v_before) == set(v_after), f"Value name set changed: +{set(v_after)-set(v_before)} -{set(v_before)-set(v_after)}"

    changed = {vp: (v_before[vp], v_after[vp]) for vp in v_before if v_before[vp] != v_after[vp]}
    expected_paths = {"\\" + kp + "\\" + vn for kp, vn, _, _, _ in edits}
    unexpected = set(changed) - expected_paths
    assert not unexpected, f"Unexpected value diffs: {unexpected}"

    # Verify decoded values and critical sanity invariants
    reg = Registry.Registry(str(dst))
    print(f"=== USB Branding Patch Verified (--vid-mode={args.vid_mode}) ===")
    print(f"  SRC: {src} ({orig_size:,} B, seq={orig_seq1}/{orig_seq2}, sha256={src_sha})")
    print(f"  DST: {dst} ({new_size:,} B, +0 B, binslen=0x{new_bins:x}, seq={new_seq1}, chk=0x{chk_stored:08x}, sha256={sha256_file(dst)})")
    print(f"  Tree integrity: {len(k_after):,} keys, {len(v_after):,} values, {len(changed)} changed (0 unexpected)")
    for kp, vn, _, _, exp in edits:
        got = reg.open(kp).value(vn).value()
        assert got == exp, f"Readback mismatch {kp}\\{vn}: {got!r} != {exp!r}"
        print(f"  OK  {kp}\\{vn} = {got!r}")


if __name__ == "__main__":
    main()
