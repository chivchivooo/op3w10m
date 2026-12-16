#!/usr/bin/env python3
"""Surgical SYSTEM hive delta patcher for OnePlus 3 Microphone / Audio Capture.

Applies cleanly onto ANY live Run 87..108+ SYSTEM.replayed hive without clobbering
Run 87 TopologySpeaker (DeviceID=15, ChannelAllocation=1), Run 93+ PMIC/service edits,
or Run 108 touch configuration.

Updates ONLY:
  - <CurrentControlSet>\\Services\\QCAUD\\TopologyHandsetMic\\Device0\\DeviceConfig\\ChannelAllocation: 2 -> 1
  - <CurrentControlSet>\\Services\\QCAUD\\TopologyMicIn\\Device0\\DeviceConfig\\ChannelAllocation:      3 -> 1

Usage:
  python patch_system_mic.py --in-hive <live_SYSTEM.replayed> --out-hive <SYSTEM.mic_patched>
"""
import argparse
import hashlib
from pathlib import Path
import shutil
import struct
import sys

from Registry import Registry

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, __import__("os").environ.get("HIVEDIT_DIR", str(ROOT / "tools")))
from hivedit import Hive, REG_DWORD  # noqa: E402


def regf_header_checksum(hdr_512: bytes) -> int:
    x = 0
    for off in range(0, 0x1FC, 4):
        x ^= struct.unpack_from("<I", hdr_512, off)[0]
    if x == 0xFFFFFFFF:
        return 0xFFFFFFFE
    if x == 0:
        return 1
    return x


def patch_system_mic_hive(src_hive: Path, dst_hive: Path, deterministic_ts: bool = True) -> dict:
    src_bytes = src_hive.read_bytes()
    if src_bytes[:4] != b"regf":
        raise ValueError(f"Input {src_hive} is not a valid regf hive")
    seq1_in, seq2_in = struct.unpack_from("<II", src_bytes, 4)
    if seq1_in != seq2_in:
        raise ValueError(
            f"Input hive {src_hive} has unreplayed transaction logs (seq1={seq1_in} != seq2={seq2_in}); "
            f"replay .LOG1/.LOG2 into SYSTEM.replayed first!"
        )
    orig_ts = struct.unpack_from("<Q", src_bytes, 12)[0]

    # Read pre-patch state via independent python-registry parser
    reg_pre = Registry.Registry(str(src_hive))
    cur_num = reg_pre.open("Select").value("Current").value()
    ccs = f"ControlSet{cur_num:03d}"
    prev_handset_ch = reg_pre.open(rf"{ccs}\Services\QCAUD\TopologyHandsetMic\Device0\DeviceConfig").value("ChannelAllocation").value()
    prev_micin_ch = reg_pre.open(rf"{ccs}\Services\QCAUD\TopologyMicIn\Device0\DeviceConfig").value("ChannelAllocation").value()

    if src_hive.resolve() != dst_hive.resolve():
        shutil.copy2(src_hive, dst_hive)

    h = Hive(str(dst_hive))

    def nav(path: str):
        nk = h.root
        for part in path.split("\\"):
            nk = h.child(nk, part)
            if nk is None:
                raise KeyError(f"Missing registry key path: {path} (at {part})")
        return nk

    handset_d0 = nav(rf"{ccs}\Services\QCAUD\TopologyHandsetMic\Device0\DeviceConfig")
    micin_d0 = nav(rf"{ccs}\Services\QCAUD\TopologyMicIn\Device0\DeviceConfig")

    h.set_value(handset_d0, "ChannelAllocation", REG_DWORD, struct.pack("<I", 1))
    h.set_value(micin_d0, "ChannelAllocation", REG_DWORD, struct.pack("<I", 1))
    h.finish()

    if deterministic_ts:
        buf = bytearray(dst_hive.read_bytes())
        struct.pack_into("<Q", buf, 12, orig_ts + 10_000_000)
        struct.pack_into("<I", buf, 0x1FC, regf_header_checksum(buf[:512]))
        dst_hive.write_bytes(buf)

    # Independently verify post-patch hive via python-registry
    reg_post = Registry.Registry(str(dst_hive))
    expected_cfgs = {
        rf"{ccs}\Services\QCAUD\TopologyHandsetMic\Device0\DeviceConfig": (6, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologyHandsetMic\Device1\DeviceConfig": (501, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologyMicIn\Device0\DeviceConfig": (601, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologyMicIn\Device1\DeviceConfig": (502, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologyMicArray1\Device0\DeviceConfig": (11, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologyMicArray1\Device1\DeviceConfig": (503, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologyMicHeadset\Device0\DeviceConfig": (8, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologySpeaker\Device0\DeviceConfig": (15, 1, 16, 48000),
        rf"{ccs}\Services\QCAUD\TopologyHandsetSpeaker\Device0\DeviceConfig": (7, 1, 16, 48000),
    }
    verified = {}
    for rel_path, exp in expected_cfgs.items():
        k = reg_post.open(rel_path)
        got = (
            k.value("DeviceID").value(),
            k.value("ChannelAllocation").value(),
            k.value("SampleBitLength").value(),
            k.value("SampleRate").value(),
        )
        if got != exp:
            raise ValueError(f"Post-patch mismatch at {rel_path}: got {got}, expected {exp}")
        verified[rel_path] = {"DeviceID": got[0], "ChannelAllocation": got[1], "SampleBitLength": got[2], "SampleRate": got[3]}

    out_bytes = dst_hive.read_bytes()
    seq1_out, seq2_out = struct.unpack_from("<II", out_bytes, 4)
    if seq1_out != seq2_out:
        raise ValueError(f"Output hive seq mismatch: {seq1_out} != {seq2_out}")

    return {
        "in_hive": str(src_hive),
        "out_hive": str(dst_hive),
        "ccs": ccs,
        "seq_in": seq1_in,
        "seq_out": seq1_out,
        "prev_TopologyHandsetMic_Device0_ChannelAllocation": prev_handset_ch,
        "prev_TopologyMicIn_Device0_ChannelAllocation": prev_micin_ch,
        "sha256": hashlib.sha256(out_bytes).hexdigest(),
        "size_bytes": len(out_bytes),
        "verified_endpoints": verified,
    }


def main():
    ap = argparse.ArgumentParser(description="Apply surgical OnePlus 3 microphone QCAUD delta to a live SYSTEM.replayed hive.")
    ap.add_argument("--in-hive", required=True, type=Path, help="Input replayed SYSTEM hive (seq1 == seq2)")
    ap.add_argument("--out-hive", required=True, type=Path, help="Output patched SYSTEM hive")
    ap.add_argument("--wall-clock-ts", action="store_true", help="Use wall-clock timestamp instead of deterministic orig_ts + 1s")
    args = ap.parse_args()

    res = patch_system_mic_hive(args.in_hive, args.out_hive, deterministic_ts=not args.wall_clock_ts)
    print(
        f"OK: {res['out_hive']} ({res['size_bytes']} B, seq {res['seq_in']}->{res['seq_out']}, "
        f"{res['ccs']}: HandsetMic ch {res['prev_TopologyHandsetMic_Device0_ChannelAllocation']}->1, "
        f"MicIn ch {res['prev_TopologyMicIn_Device0_ChannelAllocation']}->1) "
        f"sha256={res['sha256']}"
    )


if __name__ == "__main__":
    main()
