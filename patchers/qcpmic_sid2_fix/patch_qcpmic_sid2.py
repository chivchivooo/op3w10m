#!/usr/bin/env python3
"""
Minimal surgical patcher for HP Elite x3 retail qcpmic8996.sys -> qcpmic8996.pmi8994_sid2.sys.

Root cause (binary-verified across all 680 .pdata functions of qcpmic8996.sys):
  In pm_int_init_config (VA 0x00438368, section PAGE), the PMI8994 (PMIC model 0x0A)
  branch initializes base_slave_id (stored at [0x00432D08 + pmic*0x10 + 0x0C]) with:
      0x00438450:  00 27   movs r7, #0   ; BUG: routes PMI8994 relative SID 0/1 IRQs to PM8994 SID 0/1!
  whereas the PMI8996 (PMIC model 0x11) branch at 0x00438490 correctly uses:
      0x00438490:  02 27   movs r7, #2   ; PMI8994/PMI8996 primary SPMI slave ID = 2 (secondary = 3).

  Because every direct SPMI call in qcpmic8996.sys computes:
      SPMI_ADDR = reg_addr | (slave_id << 16)   (orr.w r2, r1, r5, lsl #16)
  changing base_slave_id from 0 to 2 (0b10):
    - Fixes all PMI8994 relative-SID 0/1 interrupt accesses (0x0000xxxx -> 0x0002xxxx,
      0x0001xxxx -> 0x0003xxxx), including PM02 (QCOM2458\\2) GpioInt IOCTL 0x80050fb8.
    - Is bit-exact idempotent on absolute-SID 2/3 addresses (including the hardcoded
      PMI8994 USBIN literal 0x00021300 at 0x004384E0: (2 << 16) | 0x00021300 == 0x00021300).
    - Leaves PM8994 (pmic=0, model=0x09, 0x004383B6: movs r7, #0) completely untouched.

Preserves exact file size (242,792 B) and PE Security Directory certificate table layout
(0x38C00, size 0x2868) identically to QcTree8996.bypass4_cpu0.sys, with recomputed PE CheckSum
and zero .reloc conflicts.
"""

import argparse
import hashlib
import pathlib
import struct
import sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

STOCK_DEFAULT = pathlib.Path("qcpmic8996.sys")
OUT_DIR = pathlib.Path(".")
OUT_DEFAULT = OUT_DIR / "qcpmic8996.pmi8994_sid2.sys"

EXPECTED_STOCK_SHA256 = "d7f50f64fc1d44c2d0b85b053af76868894019873ab424a9d4e17da7f628249c"
EXPECTED_STOCK_SIZE = 242792
EXPECTED_IMAGE_BASE = 0x00400000
EXPECTED_STOCK_CSUM = 0x0003C513
EXPECTED_CERT_OFF = 0x00038C00
EXPECTED_CERT_SIZE = 0x00002868

PATCH_VA = 0x00438450
PATCH_RAW = 0x00034A50
STOCK_INSN = b"\x00\x27"    # movs r7, #0
PATCHED_INSN = b"\x02\x27"  # movs r7, #2

PM8994_SITE_VA = 0x004383B6   # movs r7, #0 (must remain untouched)
PMI8996_SITE_VA = 0x00438490  # movs r7, #2 (reference)


def pe_checksum(data: bytes) -> int:
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    csum_off = pe_off + 24 + 64
    s = 0
    n = len(data)
    for i in range(0, n, 2):
        if i == csum_off or i == csum_off + 2:
            continue
        w = data[i] | ((data[i + 1] if i + 1 < n else 0) << 8)
        s += w
        s = (s & 0xFFFF) + (s >> 16)
    s = (s & 0xFFFF) + (s >> 16)
    return (s + n) & 0xFFFFFFFF


def parse_pe(data: bytes):
    assert data[:2] == b"MZ", "Not a PE image"
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe_off : pe_off + 4] == b"PE\x00\x00", "Invalid PE signature"
    machine, nsec = struct.unpack_from("<HH", data, pe_off + 4)
    assert machine == 0x01C4, f"Expected ARMNT (0x01C4), got {machine:#x}"
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    assert magic == 0x010B, f"Expected PE32 (0x10B), got {magic:#x}"
    image_base = struct.unpack_from("<I", data, opt_off + 28)[0]
    csum_off = opt_off + 64
    csum = struct.unpack_from("<I", data, csum_off)[0]
    # Data directories start at opt_off + 96:
    #   [4] Security Directory (file offset, size)
    #   [5] Base Relocation Table (rva, size)
    cert_off, cert_sz = struct.unpack_from("<II", data, opt_off + 96 + 4 * 8)
    reloc_rva, reloc_sz = struct.unpack_from("<II", data, opt_off + 96 + 5 * 8)

    secs = {}
    sec_list = []
    so = opt_off + opt_sz
    for i in range(nsec):
        o = so + i * 40
        name = data[o : o + 8].rstrip(b"\x00").decode("latin1")
        vsz, va, rsz, ro = struct.unpack_from("<IIII", data, o + 8)
        rec = (name, va, vsz, ro, rsz)
        secs[name] = rec
        sec_list.append(rec)

    return {
        "pe_off": pe_off,
        "image_base": image_base,
        "csum_off": csum_off,
        "csum": csum,
        "cert_off": cert_off,
        "cert_sz": cert_sz,
        "reloc_rva": reloc_rva,
        "reloc_sz": reloc_sz,
        "secs": secs,
        "sec_list": sec_list,
    }


def va_to_raw(info, va: int) -> int:
    rva = va - info["image_base"]
    for name, sva, svsz, ro, rsz in info["sec_list"]:
        if sva <= rva < sva + max(svsz, rsz):
            return ro + (rva - sva)
    raise ValueError(f"VA {va:#x} not mapped in any section")


def collect_reloc_vas(data: bytes, info):
    reloc_raw = va_to_raw(info, info["image_base"] + info["reloc_rva"])
    end = reloc_raw + info["reloc_sz"]
    pos = reloc_raw
    entries = []
    while pos + 8 <= end:
        page_rva, block_sz = struct.unpack_from("<II", data, pos)
        if block_sz == 0:
            break
        n_ent = (block_sz - 8) // 2
        for j in range(n_ent):
            ent = struct.unpack_from("<H", data, pos + 8 + j * 2)[0]
            rtype = ent >> 12
            roff = ent & 0x0FFF
            if rtype == 0:
                continue
            va = info["image_base"] + page_rva + roff
            # ARM_MOV32T (type 7) spans 8 bytes (movw+movt); HIGHLOW (type 3) spans 4 bytes
            width = 8 if rtype == 7 else 4
            entries.append((va, rtype, width))
        pos += block_sz
    return entries


def main() -> int:
    ap = argparse.ArgumentParser(description="Patch qcpmic8996.sys PMI8994 pm_int base_slave_id 0 -> 2")
    ap.add_argument("--stock", type=pathlib.Path, default=STOCK_DEFAULT)
    ap.add_argument("--out", type=pathlib.Path, default=OUT_DEFAULT)
    args = ap.parse_args()

    stock = args.stock.read_bytes()
    stock_sha = hashlib.sha256(stock).hexdigest()
    assert len(stock) == EXPECTED_STOCK_SIZE, f"Unexpected size {len(stock)} != {EXPECTED_STOCK_SIZE}"
    assert stock_sha == EXPECTED_STOCK_SHA256, f"Stock SHA-256 mismatch: {stock_sha}"

    info = parse_pe(stock)
    assert info["image_base"] == EXPECTED_IMAGE_BASE
    assert info["csum"] == EXPECTED_STOCK_CSUM, f"Unexpected stock checksum {info['csum']:#x}"
    assert pe_checksum(stock) == EXPECTED_STOCK_CSUM, "Stock PE checksum self-check failed"
    assert info["cert_off"] == EXPECTED_CERT_OFF and info["cert_sz"] == EXPECTED_CERT_SIZE
    assert info["cert_off"] + info["cert_sz"] == len(stock)

    # Confirm VA -> raw mapping matches PAGE section
    calc_raw = va_to_raw(info, PATCH_VA)
    assert calc_raw == PATCH_RAW, f"VA->raw mismatch: {calc_raw:#x} != {PATCH_RAW:#x}"

    # Confirm exact stock instruction bytes at target + reference sites
    assert stock[PATCH_RAW : PATCH_RAW + 2] == STOCK_INSN, (
        f"Stock bytes at {PATCH_VA:#x} mismatch: {stock[PATCH_RAW:PATCH_RAW+2].hex()}"
    )
    pm8994_raw = va_to_raw(info, PM8994_SITE_VA)
    pmi8996_raw = va_to_raw(info, PMI8996_SITE_VA)
    assert stock[pm8994_raw : pm8994_raw + 2] == b"\x00\x27", "PM8994 movs r7, #0 anchor mismatch"
    assert stock[pmi8996_raw : pmi8996_raw + 2] == b"\x02\x27", "PMI8996 movs r7, #2 anchor mismatch"

    # Verify zero .reloc conflict at [PATCH_VA, PATCH_VA + 2)
    relocs = collect_reloc_vas(stock, info)
    conflicts = [r for r in relocs if not (r[0] + r[2] <= PATCH_VA or r[0] >= PATCH_VA + 2)]
    assert not conflicts, f"Relocation conflicts at {PATCH_VA:#x}: {conflicts}"
    nearby = [r for r in relocs if abs(r[0] - PATCH_VA) <= 0x60]

    # Disassemble stock window around PATCH_VA
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    stock_insns = list(md.disasm(stock[PATCH_RAW - 6 : PATCH_RAW + 8], PATCH_VA - 6))
    assert any(i.address == PATCH_VA and i.mnemonic == "movs" and i.op_str == "r7, #0" for i in stock_insns)

    # Apply minimal 1-byte code patch (0x00 -> 0x02 at 0x034A50)
    patched = bytearray(stock)
    patched[PATCH_RAW : PATCH_RAW + 2] = PATCHED_INSN

    # Recompute PE CheckSum preserving exact file size & certificate table
    new_csum = pe_checksum(bytes(patched))
    struct.pack_into("<I", patched, info["csum_off"], new_csum)
    assert pe_checksum(bytes(patched)) == new_csum
    assert len(patched) == EXPECTED_STOCK_SIZE
    assert bytes(patched[EXPECTED_CERT_OFF:]) == stock[EXPECTED_CERT_OFF:]

    # Verify Capstone disassembly of patched window
    patched_insns = list(md.disasm(bytes(patched[PATCH_RAW - 6 : PATCH_RAW + 8]), PATCH_VA - 6))
    assert any(i.address == PATCH_VA and i.mnemonic == "movs" and i.op_str == "r7, #2" for i in patched_insns)

    # Audit exact byte diffs across entire image
    diffs = [
        (i, stock[i], patched[i])
        for i in range(len(stock))
        if stock[i] != patched[i]
    ]
    allowed_offsets = {PATCH_RAW} | set(range(info["csum_off"], info["csum_off"] + 4))
    assert all(off in allowed_offsets for off, _, _ in diffs), f"Unexpected byte diffs: {diffs}"

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(bytes(patched))
    out_sha = hashlib.sha256(bytes(patched)).hexdigest()

    print("=== qcpmic8996.pmi8994_sid2.sys PATCH SUMMARY ===")
    print(f"  Stock   : {args.stock} ({len(stock)} B)")
    print(f"            SHA-256  = {stock_sha}")
    print(f"            CheckSum = 0x{info['csum']:08x}")
    print(f"  Patched : {args.out} ({len(patched)} B)")
    print(f"            SHA-256  = {out_sha}")
    print(f"            CheckSum = 0x{new_csum:08x}")
    print(f"  CertDir : off=0x{info['cert_off']:05x} size=0x{info['cert_sz']:04x} (100% preserved)")
    print(f"  Relocs  : {len(relocs)} total, 0 conflicts at 0x{PATCH_VA:08x}; nearby={[(hex(v), t) for v, t, _ in nearby]}")
    print(f"  Diffs   : {len(diffs)} byte(s) changed across {len(stock)} B:")
    for off, old_b, new_b in diffs:
        tag = "CODE (VA 0x00438450 movs r7,#0 -> #2)" if off == PATCH_RAW else "PE OptionalHeader.CheckSum"
        print(f"            raw 0x{off:05x}: 0x{old_b:02x} -> 0x{new_b:02x}  [{tag}]")
    print("\n  Before (PAGE 0x0043844A..0x00438458):")
    for ins in stock_insns:
        print(f"    0x{ins.address:08x}: {ins.bytes.hex():<8} {ins.mnemonic} {ins.op_str}")
    print("  After  (PAGE 0x0043844A..0x00438458):")
    for ins in patched_insns:
        print(f"    0x{ins.address:08x}: {ins.bytes.hex():<8} {ins.mnemonic} {ins.op_str}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
