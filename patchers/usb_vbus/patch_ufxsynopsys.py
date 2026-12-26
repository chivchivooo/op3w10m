#!/usr/bin/env python3
"""
ufxsynopsys.sys (USB device mode): notice when the cable is unplugged.

HP's charger filter makes this driver skip the ACPI method that reports the
cable, so it always believes that a cable is attached, and USB blocks deep
standby. One skipped branch (2 bytes) becomes a nop, so the driver asks ACPI too.
Needs boot/grand_master_v3 (patch 04) and op3touch.sys, which send the events.

The signature no longer fits the file and is removed.

Usage: python3 patch_ufxsynopsys.py <stock ufxsynopsys.sys> <output.sys>
"""
import hashlib
import os
import struct
import sys
import pefile

EXPECTED_SRC_SHA256 = "8934387d714787a2965f172a4ff449f0827f4a90ebb2f6cd0cb40f641f97bac4"
EXPECTED_SRC_SIZE = 120864
EXPECTED_LAST_SEC_END = 0x1B000  # 110,592 bytes

PATCH_VA = 0x000263A2
CONTEXT_VA = 0x00026398
EXPECTED_CONTEXT_BEFORE = bytes.fromhex("28462360fef7cefa002802da2846fff7eff89df8cc30abb1")
EXPECTED_CONTEXT_AFTER  = bytes.fromhex("28462360fef7cefa002800bf2846fff7eff89df8cc30abb1")


def calc_pe_checksum(buf: bytes, csum_offset: int) -> int:
    """Standard Windows PE CheckSumMappedFile 16-bit folded sum + file length."""
    total = 0
    n = len(buf)
    # Pad to 2-byte boundary if needed
    padded = buf if (n % 2 == 0) else (buf + b"\x00")
    for off in range(0, len(padded), 2):
        if off == csum_offset or off == csum_offset + 2:
            continue
        word = struct.unpack_from("<H", padded, off)[0]
        total += word
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + n) & 0xFFFFFFFF


def main() -> int:
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    src, dst = sys.argv[1:]

    raw = open(src, "rb").read()
    src_sha = hashlib.sha256(raw).hexdigest()
    print(f"Input:  {src}")
    print(f"  Size:   {len(raw)} bytes")
    print(f"  SHA256: {src_sha}")

    if len(raw) != EXPECTED_SRC_SIZE:
        raise RuntimeError(f"Unexpected input size: {len(raw)} != {EXPECTED_SRC_SIZE}")
    if src_sha != EXPECTED_SRC_SHA256:
        raise RuntimeError(f"Unexpected input SHA256: {src_sha} != {EXPECTED_SRC_SHA256}")

    pe = pefile.PE(data=raw)
    ib = pe.OPTIONAL_HEADER.ImageBase
    assert ib == 0x00010000, f"Unexpected ImageBase: {ib:#x}"

    # Verify section bounds & Authenticode cert offset
    last_sec_end = max(s.PointerToRawData + s.SizeOfRawData for s in pe.sections)
    sec_dir = pe.OPTIONAL_HEADER.DATA_DIRECTORY[4]
    print(f"  Sections end: 0x{last_sec_end:x} ({last_sec_end} bytes)")
    print(f"  Stock CertDir: off=0x{sec_dir.VirtualAddress:x}, size=0x{sec_dir.Size:x}")
    assert last_sec_end == EXPECTED_LAST_SEC_END, f"Unexpected last_sec_end: {last_sec_end:#x}"
    assert sec_dir.VirtualAddress == EXPECTED_LAST_SEC_END, "CertDir does not start at last_sec_end"
    assert sec_dir.VirtualAddress + sec_dir.Size == len(raw), "CertDir does not reach EOF"

    ctx_foff = pe.get_offset_from_rva(CONTEXT_VA - ib)
    patch_foff = pe.get_offset_from_rva(PATCH_VA - ib)
    assert patch_foff == ctx_foff + 10 == 0x163A2, f"Unexpected patch_foff: {patch_foff:#x}"

    got_ctx = raw[ctx_foff : ctx_foff + len(EXPECTED_CONTEXT_BEFORE)]
    if got_ctx != EXPECTED_CONTEXT_BEFORE:
        raise RuntimeError(f"Context mismatch at 0x{ctx_foff:x}: got {got_ctx.hex()}")

    # 1. Strip trailing stale Authenticode cert blob (keep exact section image up to 0x1B000)
    out = bytearray(raw[:EXPECTED_LAST_SEC_END])

    # 2. Apply surgical 2-byte Thumb NOP at VA 0x000263A2 (foff 0x163A2): 02 DA -> 00 BF
    assert out[patch_foff : patch_foff + 2] == b"\x02\xda"
    out[patch_foff : patch_foff + 2] = b"\x00\xbf"
    assert bytes(out[ctx_foff : ctx_foff + len(EXPECTED_CONTEXT_AFTER)]) == EXPECTED_CONTEXT_AFTER

    # 3. Zero PE Security Directory (DATA_DIRECTORY[4])
    cert_dir_foff = sec_dir.get_file_offset()
    assert struct.unpack_from("<II", out, cert_dir_foff) == (EXPECTED_LAST_SEC_END, sec_dir.Size)
    struct.pack_into("<II", out, cert_dir_foff, 0, 0)

    # 4. Recompute and update PE CheckSum
    csum_foff = pe.OPTIONAL_HEADER.get_file_offset() + 0x40  # CheckSum is at OptionalHeader+0x40
    assert struct.unpack_from("<I", out, csum_foff)[0] == pe.OPTIONAL_HEADER.CheckSum
    new_csum = calc_pe_checksum(bytes(out), csum_foff)
    struct.pack_into("<I", out, csum_foff, new_csum)

    # Cross-check with pefile.generate_checksum()
    pe_out = pefile.PE(data=bytes(out))
    pefile_csum = pe_out.generate_checksum()
    assert new_csum == pefile_csum == pe_out.OPTIONAL_HEADER.CheckSum, (
        f"CheckSum mismatch: ours={new_csum:#x}, pefile={pefile_csum:#x}, hdr={pe_out.OPTIONAL_HEADER.CheckSum:#x}"
    )

    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    with open(dst, "wb") as fp:
        fp.write(out)

    out_sha = hashlib.sha256(out).hexdigest()
    print(f"\nOutput: {dst}")
    print(f"  Size:     {len(out)} bytes (0x{len(out):x})")
    print(f"  CheckSum: 0x{new_csum:08x} (verified == pefile.generate_checksum())")
    print(f"  CertDir:  (0x0, 0x0)")
    print(f"  SHA256:   {out_sha}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
