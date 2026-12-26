#!/usr/bin/env python3
"""
Patch PcieDxe in the HP Elite x3 32-bit UEFI volume (elite-x3-uefi-nopatch.fd).

HP's firmware turns on the PCIe L1.1/L1.2 link states. On the OnePlus 3 the
Wi-Fi chip then hangs in standby. Two instructions change from
`orr.w r1, r0, #0xf` to `bic.w r1, r0, #0xf`, so these states stay off and all
other bits of the register keep their value.

Needs LzmaCompress from EDK2 BaseTools. Set LZMA_COMPRESS to its path if it is
not in PATH.
"""

import argparse
import hashlib
import lzma
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

EXPECTED_FD_SHA256 = "b8f3c2cda40626c91414c81f11b239bb69f92e3a5bd8cd69197fb8efb180d563"
EXPECTED_FD_SIZE = 0x180000
EXPECTED_PCIEDXE_SHA256 = "6d346e588bd40fb4abd2fe109cfffd6e488f526aed43722022fa05d430827d20"

OUTER_FFS_GUID = bytes([
    0x93, 0xFD, 0x21, 0x9E, 0x72, 0x9C, 0x15, 0x4C,
    0x8C, 0x4B, 0xE7, 0x7F, 0x1D, 0xB2, 0xD7, 0x92,
])  # 9e21fd93-9c72-4c15-8c4b-e77f1db2d792
LZMA_SEC_GUID = bytes([
    0x98, 0x58, 0x4E, 0xEE, 0x14, 0x39, 0x59, 0x42,
    0x9D, 0x6E, 0xDC, 0x7B, 0xD7, 0x94, 0x03, 0xCF,
])  # ee4e5898-3914-4259-9d6e-dc7bd79403cf
PCIEDXE_FFS_GUID = bytes([
    0x04, 0x00, 0xB8, 0x93, 0xB3, 0x9F, 0xD4, 0x11,
    0x9A, 0x3A, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D,
])  # 93b80004-9fb3-11d4-9a3a-0090273fc14d

# Exact Thumb-2 instructions in PcieDxe.efi!0x4480
ORR_L1SS = bytes.fromhex("40f00f01")  # orr.w r1, r0, #0xf
BIC_L1SS = bytes.fromhex("20f00f01")  # bic.w r1, r0, #0xf
ORR_LTR = bytes.fromhex("40f48061")   # orr.w r1, r0, #0x400
BIC_LTR = bytes.fromhex("20f48061")   # bic.w r1, r0, #0x400

L1SS_SITES = (0x44CC, 0x454A)
LTR_SITES = (0x44EC, 0x4564)


def u24_get(buf: bytes, off: int) -> int:
    return buf[off] | (buf[off + 1] << 8) | (buf[off + 2] << 16)


def u24_put(buf: bytearray, off: int, val: int) -> None:
    assert 0 <= val < (1 << 24)
    buf[off] = val & 0xFF
    buf[off + 1] = (val >> 8) & 0xFF
    buf[off + 2] = (val >> 16) & 0xFF


def ffs_header_checksum(hdr24: bytes) -> int:
    """UEFI PI spec FFS header checksum: 8-bit sum over 24B header excluding
    IntegrityCheck.Checksum.File (byte 17) and State (byte 23) must == 0."""
    s = 0
    for i in range(23):
        if i in (16, 17):
            continue
        s = (s + hdr24[i]) & 0xFF
    return (-s) & 0xFF


def fv_header_checksum(fv: bytes) -> int:
    hdr_len = struct.unpack_from("<H", fv, 0x30)[0]
    s = 0
    for off in range(0, hdr_len, 2):
        s = (s + struct.unpack_from("<H", fv, off)[0]) & 0xFFFF
    return s


def locate_compressed_ffs(fd: bytes):
    assert fd[0x28:0x2C] == b"_FVH", "Outer FV signature missing"
    assert fv_header_checksum(fd) == 0, "Outer FV header checksum invalid"
    fv_len = struct.unpack_from("<Q", fd, 0x20)[0]
    hdr_len = struct.unpack_from("<H", fd, 0x30)[0]
    assert fv_len == len(fd) == EXPECTED_FD_SIZE

    off = hdr_len
    while off + 24 <= fv_len:
        if fd[off:off + 16] == b"\xFF" * 16:
            break
        fsize = u24_get(fd, off + 20)
        assert fsize >= 24 and off + fsize <= fv_len
        if fd[off:off + 16] == OUTER_FFS_GUID:
            hdr_cs, data_cs, ftype, attrs = struct.unpack_from("<BBBB", fd, off + 16)
            assert hdr_cs == ffs_header_checksum(fd[off:off + 24]), "Outer FFS hdr checksum mismatch"
            assert (attrs & 0x40) == 0 and data_cs == 0xAA, f"Unexpected outer FFS attrs=0x{attrs:02x} data_cs=0x{data_cs:02x}"
            soff = off + 24
            ssize = u24_get(fd, soff)
            stype = fd[soff + 3]
            assert stype == 0x02, f"Expected GUID_DEFINED section (0x02), got 0x{stype:02x}"
            assert fd[soff + 4:soff + 20] == LZMA_SEC_GUID, "Unexpected GUID_DEFINED GUID"
            data_off = struct.unpack_from("<H", fd, soff + 20)[0]
            assert data_off == 0x18
            # Verify rest of outer FV after this FFS is all 0xFF free space
            tail = fd[off + fsize:]
            assert all(b == 0xFF for b in tail), "Non-0xFF bytes follow compressed FFS in outer FV!"
            return off, fsize, soff, ssize, data_off
        off = (off + fsize + 7) & ~7
    raise RuntimeError("Compressed inner FV FFS not found")


def locate_pciedxe_in_decomp(decomp: bytes):
    # Inner decompressed payload: [0..4) raw sec, [4..end) EFI_SECTION_FIRMWARE_VOLUME_IMAGE
    s0_sz = u24_get(decomp, 0)
    assert s0_sz == 4 and decomp[3] == 0x19
    fv_sec_off = 4
    fv_sec_sz = u24_get(decomp, fv_sec_off)
    assert decomp[fv_sec_off + 3] == 0x17 and fv_sec_off + fv_sec_sz == len(decomp)

    fv_base = fv_sec_off + 4
    fv = decomp[fv_base:]
    assert fv[0x28:0x2C] == b"_FVH"
    assert fv_header_checksum(fv) == 0, "Inner FV header checksum invalid"
    ext_off = struct.unpack_from("<H", fv, 0x34)[0]
    ext_sz = struct.unpack_from("<I", fv, ext_off + 16)[0] if ext_off else 0
    off = ((ext_off + ext_sz + 7) & ~7) if ext_off else struct.unpack_from("<H", fv, 0x30)[0]
    fv_len = struct.unpack_from("<Q", fv, 0x20)[0]

    while off + 24 <= fv_len:
        if fv[off:off + 16] == b"\xFF" * 16:
            break
        fsize = u24_get(fv, off + 20)
        if fv[off:off + 16] == PCIEDXE_FFS_GUID:
            hdr_cs, data_cs, ftype, attrs = struct.unpack_from("<BBBB", fv, off + 16)
            assert ftype == 0x07
            assert hdr_cs == ffs_header_checksum(fv[off:off + 24])
            assert (attrs & 0x40) == 0 and data_cs == 0xAA, f"Unexpected PcieDxe FFS attrs=0x{attrs:02x}"
            soff = off + 24
            send = off + fsize
            pe_rel = None
            ui_name = None
            while soff + 4 <= send:
                ssize = u24_get(fv, soff)
                stype = fv[soff + 3]
                if stype == 0x10:
                    pe_rel = (fv_base + soff + 4, ssize - 4)
                elif stype == 0x15:
                    ui_name = fv[soff + 4:soff + ssize].decode("utf-16-le", errors="ignore").rstrip("\x00")
                soff = (soff + ssize + 3) & ~3
            assert ui_name == "PcieDxe" and pe_rel is not None
            return fv_base + off, fsize, pe_rel[0], pe_rel[1]
        off = (off + fsize + 7) & ~7
    raise RuntimeError("PcieDxe FFS not found inside inner FV")


def lzma_compress_edk2(raw: bytes, props_5b: bytes) -> bytes:
    """Compress raw bytes using EDK2 BaseTools LzmaCompress (exact LZMA SDK encoder
    with writeEndMark=0 + 13-byte header matching UEFI LzmaCustomDecompressLib)."""
    assert len(props_5b) == 5
    prop_byte = props_5b[0]
    dict_size = struct.unpack_from("<I", props_5b, 1)[0]
    lc = prop_byte % 9
    rem = prop_byte // 9
    lp = rem % 5
    pb = rem // 5
    # Verify dict_size is power of 2 -> -d <log2(dict_size)>
    d_bits = dict_size.bit_length() - 1
    assert (1 << d_bits) == dict_size, f"Non power-of-2 dict_size 0x{dict_size:x}"

    edk2_lzma = os.environ.get("LZMA_COMPRESS") or shutil.which("LzmaCompress")
    if not edk2_lzma:
        sys.exit("LzmaCompress (EDK2 BaseTools) not found. Set LZMA_COMPRESS=/path/to/LzmaCompress")
    with tempfile.TemporaryDirectory(prefix="pciedxe_lzma_") as td:
        td_p = Path(td)
        in_f = td_p / "in.bin"
        out_f = td_p / "out.lzma"
        chk_f = td_p / "chk.bin"
        in_f.write_bytes(raw)
        cmd_e = [edk2_lzma, "-e", "-q", "d", str(d_bits), "-o", str(out_f), str(in_f)]
        cmd_d = [edk2_lzma, "-d", "-q", "-o", str(chk_f), str(out_f)]
        subprocess.run(cmd_e, check=True, capture_output=True)
        subprocess.run(cmd_d, check=True, capture_output=True)
        comp = out_f.read_bytes()
        assert chk_f.read_bytes() == raw, "EDK2 LzmaCompress -d round-trip mismatch!"
    assert comp[:5] == props_5b, f"EDK2 LZMA props mismatch: {comp[:5].hex()} vs {props_5b.hex()}"
    assert struct.unpack_from("<Q", comp, 5)[0] == len(raw), "EDK2 LZMA uncompressed size mismatch!"
    return comp


def patch_fd(in_path: Path, out_path: Path, disable_ltr: bool = False) -> None:
    fd = in_path.read_bytes()
    in_sha = hashlib.sha256(fd).hexdigest()
    assert len(fd) == EXPECTED_FD_SIZE, f"Unexpected FD size 0x{len(fd):x}"
    assert in_sha == EXPECTED_FD_SHA256, f"Input FD SHA-256 mismatch: {in_sha}"

    outer_off, outer_fsize, outer_soff, outer_ssize, data_off = locate_compressed_ffs(fd)
    orig_comp = fd[outer_soff + data_off:outer_soff + outer_ssize]
    orig_props = orig_comp[:5]
    orig_uncomp_hdr = struct.unpack_from("<Q", orig_comp, 5)[0]
    decomp = bytearray(lzma.decompress(orig_comp))
    assert len(decomp) == orig_uncomp_hdr == 0x56BC48

    ffs_off, ffs_sz, pe_off, pe_sz = locate_pciedxe_in_decomp(decomp)
    orig_pe = bytes(decomp[pe_off:pe_off + pe_sz])
    assert hashlib.sha256(orig_pe).hexdigest() == EXPECTED_PCIEDXE_SHA256
    # Verify PE CheckSum is 0 (UEFI DXE modules omit PE CheckSum)
    pe_hdr = struct.unpack_from("<I", orig_pe, 0x3C)[0]
    assert struct.unpack_from("<I", orig_pe, pe_hdr + 24 + 64)[0] == 0

    patched_sites = []
    for site in L1SS_SITES:
        abs_off = pe_off + site
        cur = bytes(decomp[abs_off:abs_off + 4])
        assert cur == ORR_L1SS, f"Unexpected bytes at PcieDxe+0x{site:04x}: {cur.hex()} (expected {ORR_L1SS.hex()})"
        decomp[abs_off:abs_off + 4] = BIC_L1SS
        patched_sites.append((site, ORR_L1SS, BIC_L1SS))

    if disable_ltr:
        for site in LTR_SITES:
            abs_off = pe_off + site
            cur = bytes(decomp[abs_off:abs_off + 4])
            assert cur == ORR_LTR, f"Unexpected bytes at PcieDxe+0x{site:04x}: {cur.hex()} (expected {ORR_LTR.hex()})"
            decomp[abs_off:abs_off + 4] = BIC_LTR
            patched_sites.append((site, ORR_LTR, BIC_LTR))

    # Inner FFS has FFS_ATTRIB_CHECKSUM=0 (data_cs=0xAA fixed) and identical size -> inner FFS/FV headers unchanged!
    new_comp = lzma_compress_edk2(bytes(decomp), orig_props)
    new_sec_sz = data_off + len(new_comp)
    new_ffs_sz = 24 + new_sec_sz
    assert outer_off + new_ffs_sz <= EXPECTED_FD_SIZE, (
        f"Recompressed FFS overflows FD: 0x{outer_off + new_ffs_sz:x} > 0x{EXPECTED_FD_SIZE:x}"
    )

    out_fd = bytearray(fd[:outer_off])
    # Rebuild outer FFS header (24 bytes) with updated 24-bit size and recomputed header checksum
    outer_hdr = bytearray(fd[outer_off:outer_off + 24])
    u24_put(outer_hdr, 20, new_ffs_sz)
    outer_hdr[16] = ffs_header_checksum(outer_hdr)
    assert outer_hdr[17] == 0xAA  # FFS_FIXED_CHECKSUM (FFS_ATTRIB_CHECKSUM == 0)
    out_fd.extend(outer_hdr)

    # Rebuild GUID_DEFINED section header (24 bytes)
    sec_hdr = bytearray(fd[outer_soff:outer_soff + data_off])
    u24_put(sec_hdr, 0, new_sec_sz)
    out_fd.extend(sec_hdr)
    out_fd.extend(new_comp)

    # Pad remainder of 1.5 MiB FD with 0xFF
    out_fd.extend(b"\xFF" * (EXPECTED_FD_SIZE - len(out_fd)))
    assert len(out_fd) == EXPECTED_FD_SIZE

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(out_fd)

    # ---- Exhaustive Round-Trip Verification ----
    rt_fd = out_path.read_bytes()
    assert len(rt_fd) == EXPECTED_FD_SIZE
    assert rt_fd[:outer_off] == fd[:outer_off], "Bytes before compressed FFS (SEC/PEI) changed!"
    rt_off, rt_fsize, rt_soff, rt_ssize, rt_doff = locate_compressed_ffs(rt_fd)
    assert rt_off == outer_off and rt_doff == data_off
    rt_comp = rt_fd[rt_soff + rt_doff:rt_soff + rt_ssize]
    assert rt_comp[:5] == orig_props
    assert struct.unpack_from("<Q", rt_comp, 5)[0] == 0x56BC48
    rt_decomp = lzma.decompress(rt_comp)
    assert rt_decomp == bytes(decomp), "Round-trip LZMA decompress mismatch!"

    orig_decomp = lzma.decompress(orig_comp)
    diffs = [i for i in range(len(orig_decomp)) if orig_decomp[i] != rt_decomp[i]]
    expected_diff_offsets = sorted(pe_off + site for site, _, _ in patched_sites)
    assert diffs == expected_diff_offsets, f"Unexpected byte diffs in inner FV: {[hex(x) for x in diffs]}"

    rt_ffs_off, rt_ffs_sz, rt_pe_off, rt_pe_sz = locate_pciedxe_in_decomp(rt_decomp)
    rt_pe = rt_decomp[rt_pe_off:rt_pe_off + rt_pe_sz]
    out_sha = hashlib.sha256(rt_fd).hexdigest()
    rt_pe_sha = hashlib.sha256(rt_pe).hexdigest()

    print(f"Input FD       : {in_path} ({len(fd)} B, SHA-256={in_sha})")
    print(f"Output FD      : {out_path} ({len(rt_fd)} B, SHA-256={out_sha})")
    print(f"SEC/PEI prefix : 0x000000..0x{outer_off:06x} byte-identical (0 diffs; bootshim32 patches <= 0x13688 untouched)")
    print(f"Outer LZMA FFS : @ 0x{outer_off:06x} size 0x{outer_fsize:x} -> 0x{rt_fsize:x} "
          f"(comp 0x{len(orig_comp):x} -> 0x{len(rt_comp):x}, free tail 0x{EXPECTED_FD_SIZE - (outer_off + rt_fsize):x} B)")
    print(f"Outer FFS hdr  : hdr_csum 0x{fd[outer_off+16]:02x} -> 0x{rt_fd[outer_off+16]:02x}, data_csum=0xAA (fixed), outer FV csum=0x{struct.unpack_from('<H', rt_fd, 0x32)[0]:04x} OK")
    print(f"Inner FV       : decomp=0x{len(rt_decomp):x} B, PcieDxe FFS @ +0x{rt_ffs_off - 8:x}, PE @ +0x{rt_pe_off - 8:x} (0x{rt_pe_sz:x} B)")
    print(f"PcieDxe.efi    : SHA-256 {EXPECTED_PCIEDXE_SHA256} -> {rt_pe_sha}")
    for site, old_b, new_b in patched_sites:
        print(f"  PATCH +0x{site:04x}: {old_b.hex()} -> {new_b.hex()}")
    print(f"Round-trip diff: EXACTLY {len(diffs)} changed byte(s) across 5,684,296 B inner FV: {[hex(x) for x in diffs]}")
    print("PCIEDXE_L1SS_PATCH_ROUNDTRIP_PASS")


def main() -> None:
    ap = argparse.ArgumentParser(description="Patch PcieDxe.efi!0x4480 L1SS pre-arm in elite-x3-uefi-nopatch.fd")
    ap.add_argument("--input", type=Path, required=True)
    ap.add_argument("--output", type=Path, required=True)
    ap.add_argument("--disable-ltr", action="store_true", help="Also clear LTR enable (0x400) at 0x44ec & 0x4564")
    args = ap.parse_args()
    patch_fd(args.input, args.output, disable_ltr=args.disable_ltr)


if __name__ == "__main__":
    main()
