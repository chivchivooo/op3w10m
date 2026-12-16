#!/usr/bin/env python3
"""
patch_bt_nvm_bdaddr.py — Parameterized BD_ADDR TLV patcher for HP Elite x3
Qualcomm QCA6174 `nvm_tlv_3.2.bin` on OnePlus 3.

Patches ONLY tag 0x0002 (BD_ADDR, 6 bytes @ file offset 0x10..0x15, LSB-first)
from stock HP placeholder `00:00:00:00:5A:AD` (`ad5a00000000`) to your device's
factory Bluetooth MAC address (either supplied via `--mac` or read directly from
your own OnePlus 3 `/persist/bluetooth/.bt_nv.bin` via `--bt-nv`).

Verified against retail `qcbtuart8996.sys`: `nvm_tlv_3.2.bin` (1,996 B) has ZERO
trailing CRC or signature; all TLV tags are re-parsed and verified after patching.

Usage:
  python patch_bt_nvm_bdaddr.py --input nvm_tlv_3.2.bin --output nvm_tlv_3.2.op3.bin --mac 00:11:22:33:44:55
  python patch_bt_nvm_bdaddr.py --input nvm_tlv_3.2.bin --output nvm_tlv_3.2.op3.bin --bt-nv /path/to/.bt_nv.bin
"""

import argparse
import hashlib
import pathlib
import re
import struct

EXPECTED_STOCK_SIZE = 1996
EXPECTED_STOCK_SHA256 = "ace143dbbccc6bf496ea2587894ded9cf0ebc74fb67d20c3cf04904d62ed81ed"
EXPECTED_STOCK_BDADDR_LSB = bytes.fromhex("ad5a00000000")


def parse_mac_to_lsb(mac_str: str) -> bytes:
    m = re.fullmatch(r"([0-9A-Fa-f]{2})(?:[:-]?([0-9A-Fa-f]{2})){5}", mac_str.strip())
    if not m:
        raise SystemExit(f"ERROR: Invalid MAC format {mac_str!r} (expected e.g. 00:11:22:33:44:55)")
    clean = re.sub(r"[:-]", "", mac_str.strip())
    msb = bytes.fromhex(clean)
    return bytes(reversed(msb))


def parse_bt_nv_to_lsb(path: pathlib.Path) -> bytes:
    raw = path.read_bytes()
    if len(raw) < 9 or raw[0:3] != b"\x01\x01\x06":
        raise SystemExit(f"ERROR: Unexpected .bt_nv.bin header in {path} (expected 01 01 06 + 6-byte LSB MAC)")
    return raw[3:9]


def parse_tlv_tags(nvm: bytes):
    assert len(nvm) == EXPECTED_STOCK_SIZE, f"Unexpected nvm size {len(nvm)} != {EXPECTED_STOCK_SIZE}"
    tlv_type = nvm[0]
    tlv_len = int.from_bytes(nvm[1:4], "little")
    assert tlv_type == 2 and tlv_len + 4 == len(nvm), f"Invalid TLV header type={tlv_type} len={tlv_len}"
    off = 4
    tags = []
    while off < len(nvm):
        assert off + 12 <= len(nvm), f"Truncated TLV tag at 0x{off:x}"
        tid, tlen = struct.unpack_from("<HH", nvm, off)
        val = nvm[off + 12:off + 12 + tlen]
        assert len(val) == tlen, f"Truncated TLV value at 0x{off:x}"
        tags.append((off, tid, tlen, val))
        off += 12 + tlen
    assert off == len(nvm), f"Trailing bytes after TLV stream: off={off} != {len(nvm)}"
    return tags


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--input", "-i", required=True, type=pathlib.Path, help="Stock HP nvm_tlv_3.2.bin")
    ap.add_argument("--output", "-o", required=True, type=pathlib.Path, help="Output patched nvm_tlv_3.2.bin")
    grp = ap.add_mutually_exclusive_group(required=True)
    grp.add_argument("--mac", help="Bluetooth MAC address in XX:XX:XX:XX:XX:XX format (e.g. 00:11:22:33:44:55)")
    grp.add_argument("--bt-nv", type=pathlib.Path, help="Path to OP3 /persist/bluetooth/.bt_nv.bin")
    args = ap.parse_args()

    nvm = args.input.read_bytes()
    stock_sha = hashlib.sha256(nvm).hexdigest()
    assert stock_sha == EXPECTED_STOCK_SHA256, f"Stock nvm_tlv_3.2.bin SHA-256 mismatch: {stock_sha}"

    tags = parse_tlv_tags(nvm)
    assert tags[0][0] == 4 and tags[0][1] == 2 and tags[0][2] == 6
    assert tags[0][3] == EXPECTED_STOCK_BDADDR_LSB, f"Unexpected stock BD_ADDR: {tags[0][3].hex()}"
    assert sum(1 for t in tags if t[1] == 2) == 1, "Multiple tag 0x0002 entries found"

    bdaddr_lsb = parse_mac_to_lsb(args.mac) if args.mac else parse_bt_nv_to_lsb(args.bt_nv)
    patched = bytearray(nvm)
    patched[0x10:0x16] = bdaddr_lsb
    out_bytes = bytes(patched)

    # Re-parse and verify exact 6-byte diff
    diffs = [i for i in range(len(nvm)) if nvm[i] != out_bytes[i]]
    assert set(diffs).issubset({0x10, 0x11, 0x12, 0x13, 0x14, 0x15}), f"Unexpected diffs: {diffs}"
    tags2 = parse_tlv_tags(out_bytes)
    assert len(tags2) == len(tags) and tags2[0][3] == bdaddr_lsb

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(out_bytes)
    mac_pretty = ":".join(f"{b:02X}" for b in reversed(bdaddr_lsb))
    print(f"OK: Patched {args.output} ({len(out_bytes)} B)")
    print(f"  BD_ADDR : {mac_pretty} (LSB: {bdaddr_lsb.hex()})")
    print(f"  SHA-256 : {hashlib.sha256(out_bytes).hexdigest()}")
    print(f"  TLV tags: {len(tags2)} verified intact")


if __name__ == "__main__":
    main()
