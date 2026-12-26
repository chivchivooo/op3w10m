#!/usr/bin/env python3
"""
qcipcrouter8996.sys: make the proximity sensor work during calls.

OnePlus' sensor firmware puts the raw sensor value and the near/far bit into one
number. HP's sensor DLL treats every number except 0 as "near", so the screen
went off as soon as a call started. The DLL cannot be changed, because Windows
checks its signature.

The sensor messages pass through this kernel driver. The added code (prox_hook.c)
finds the proximity messages and keeps only the near/far bit. All other messages
pass unchanged.

The signature no longer fits the file and is removed.
"""

import argparse
import hashlib
import pathlib
import struct
import sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB


EXPECTED_STOCK_SHA256 = "b29703a12ace5721d18eb2f534f71229c9cb71fd17e22db179fccf0f444717db"
EXPECTED_STOCK_SIZE = 54888
EXPECTED_IMAGE_BASE = 0x00400000
EXPECTED_STOCK_CSUM = 0x000178EB
EXPECTED_CERT_OFF = 0x0000AE00
EXPECTED_CERT_SIZE = 0x00002868

PROX_SEC_RVA = 0x00012000
PROX_SEC_VA = EXPECTED_IMAGE_BASE + PROX_SEC_RVA
PROX_SEC_RO = 0x0000AE00
PROX_SEC_CHARS = 0x68000020  # CNT_CODE | MEM_EXECUTE | MEM_READ | MEM_NOT_PAGED

DATA_NEW_VSZ = 0x00002800    # expands .data BSS 0x25D0 -> 0x2800 (still within page 0x0B000..0x0BFFF)
NEW_SIZE_OF_IMAGE = 0x00013000

HOOKS = [
    # (name, call_va, orig_target_va, new_target_va)
    ("reg_server", 0x00401E78, 0x00405EF8, PROX_SEC_VA + 0x00),
    ("io_write",   0x0040DB34, 0x00402EAC, PROX_SEC_VA + 0x04),
    ("rx_cb",      0x004013F8, 0x004048BC, PROX_SEC_VA + 0x08),
    ("io_read",    0x0040DA2C, 0x004048BC, PROX_SEC_VA + 0x0C),
]

ALLOWED_EXTERNAL_TARGETS = {0x00405EF8, 0x00402EAC, 0x004048BC}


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


def encode_thumb2_bl(pc_va: int, target_va: int) -> bytes:
    off = target_va - (pc_va + 4)
    assert off % 2 == 0, f"Unaligned BL offset {off:#x}"
    assert -16777216 <= off <= 16777214, f"BL offset out of range: {off:#x}"
    s = (off >> 24) & 1
    i1 = (off >> 23) & 1
    i2 = (off >> 22) & 1
    j1 = (~(i1 ^ s)) & 1
    j2 = (~(i2 ^ s)) & 1
    imm10 = (off >> 12) & 0x3FF
    imm11 = (off >> 1) & 0x7FF
    hw1 = 0xF000 | (s << 10) | imm10
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def parse_pe(data: bytes):
    assert data[:2] == b"MZ"
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe_off : pe_off + 4] == b"PE\x00\x00"
    mach, nsec = struct.unpack_from("<HH", data, pe_off + 4)
    assert mach == 0x01C4, f"Expected ARMNT 0x01C4, got {mach:#x}"
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    assert struct.unpack_from("<H", data, opt_off)[0] == 0x010B
    ib = struct.unpack_from("<I", data, opt_off + 28)[0]
    sa, fa = struct.unpack_from("<II", data, opt_off + 32)
    sz_code = struct.unpack_from("<I", data, opt_off + 4)[0]
    sz_img, sz_hdrs, csum = struct.unpack_from("<III", data, opt_off + 56)
    ddirs = [struct.unpack_from("<II", data, opt_off + 96 + i * 8) for i in range(16)]
    so = opt_off + opt_sz
    secs = []
    for i in range(nsec):
        o = so + i * 40
        name = data[o : o + 8].rstrip(b"\x00").decode("latin1")
        vsz, va, rsz, ro = struct.unpack_from("<IIII", data, o + 8)
        chars = struct.unpack_from("<I", data, o + 36)[0]
        secs.append((name, va, vsz, ro, rsz, chars, o))
    return {
        "pe_off": pe_off,
        "nsec": nsec,
        "opt_off": opt_off,
        "opt_sz": opt_sz,
        "ib": ib,
        "sa": sa,
        "fa": fa,
        "sz_code": sz_code,
        "sz_img": sz_img,
        "sz_hdrs": sz_hdrs,
        "csum": csum,
        "ddirs": ddirs,
        "so": so,
        "secs": secs,
    }


def va_to_raw(pe, va: int) -> int:
    rva = va - pe["ib"]
    for name, sva, svsz, ro, rsz, chars, _ in pe["secs"]:
        if sva <= rva < sva + max(svsz, rsz):
            return ro + (rva - sva)
    raise ValueError(f"VA {va:#x} not mapped")


def collect_relocs(data: bytes, pe):
    rel_rva, rel_sz = pe["ddirs"][5]
    raw = va_to_raw(pe, pe["ib"] + rel_rva)
    pos = raw
    end = raw + rel_sz
    out = []
    while pos + 8 <= end:
        prva, bsz = struct.unpack_from("<II", data, pos)
        if bsz == 0:
            break
        for j in range((bsz - 8) // 2):
            ent = struct.unpack_from("<H", data, pos + 8 + j * 2)[0]
            rt, ro = ent >> 12, ent & 0xFFF
            if rt:
                width = 8 if rt == 7 else 4
                out.append((pe["ib"] + prva + ro, rt, width))
        pos += bsz
    return out


def audit_payload(payload: bytes):
    assert 0x60 <= len(payload) <= 0x1000, f"Unexpected payload size {len(payload)}"
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    # Disassemble skipping the 4-byte literal word at +0x5c (prox_get_state literal)
    literal_va = PROX_SEC_VA + 0x5C
    literal_val = struct.unpack_from("<i", payload, 0x5C)[0]
    assert (literal_va + literal_val) == 0x0040B600, (
        f"prox_get_state PC-rel target mismatch: 0x{literal_va+literal_val:08x} != 0x0040B600"
    )

    insns = []
    for start_off, end_off in [(0, 0x5C), (0x60, len(payload))]:
        pos = start_off
        while pos < end_off:
            chunk = list(md.disasm(payload[pos:end_off], PROX_SEC_VA + pos))
            assert chunk, f"Invalid Thumb-2 opcode at .prox+0x{pos:x}: {payload[pos:pos+4].hex()}"
            insns.extend(chunk)
            last = chunk[-1]
            pos = (last.address - PROX_SEC_VA) + last.size

    for ins in insns:
        m = ins.mnemonic.lower()
        assert not m.startswith("v"), f"Forbidden VFP/NEON instruction at 0x{ins.address:08x}: {m} {ins.op_str}"
        assert "ldrex" not in m and "strex" not in m, f"Forbidden exclusive op at 0x{ins.address:08x}: {m}"
        if m in ("bl", "b", "b.w"):
            assert ins.op_str.startswith("#"), f"Unexpected indirect branch at 0x{ins.address:08x}: {m} {ins.op_str}"
            tgt = int(ins.op_str[1:], 0)
            in_prox = PROX_SEC_VA <= tgt < PROX_SEC_VA + len(payload)
            assert in_prox or tgt in ALLOWED_EXTERNAL_TARGETS, (
                f"Unexpected branch target 0x{tgt:08x} at 0x{ins.address:08x}"
            )
    return len(insns)


def main() -> int:
    ap = argparse.ArgumentParser(description="Build qcipcrouter8996.op3_prox.sys")
    ap.add_argument("--stock", type=pathlib.Path, required=True)
    ap.add_argument("--payload", type=pathlib.Path, required=True, help="output of build_prox_hook.sh")
    ap.add_argument("--out", type=pathlib.Path, required=True)
    args = ap.parse_args()

    stock = args.stock.read_bytes()
    stock_sha = hashlib.sha256(stock).hexdigest()
    assert len(stock) == EXPECTED_STOCK_SIZE, f"Unexpected size {len(stock)}"
    assert stock_sha == EXPECTED_STOCK_SHA256, f"Stock SHA-256 mismatch: {stock_sha}"
    pe = parse_pe(stock)
    assert pe["ib"] == EXPECTED_IMAGE_BASE
    assert pe["sa"] == 0x1000 and pe["fa"] == 0x200
    assert pe["nsec"] == 8
    assert pe["sz_img"] == 0x12000
    assert pe["csum"] == EXPECTED_STOCK_CSUM
    assert pe_checksum(stock) == EXPECTED_STOCK_CSUM
    assert pe["ddirs"][4] == (EXPECTED_CERT_OFF, EXPECTED_CERT_SIZE)
    assert EXPECTED_CERT_OFF + EXPECTED_CERT_SIZE == len(stock)
    assert pe["so"] + (pe["nsec"] + 1) * 40 <= pe["sz_hdrs"], "No header room for 9th section"

    payload = args.payload.read_bytes()
    payload_sha = hashlib.sha256(payload).hexdigest()
    n_insns = audit_payload(payload)
    prox_rsz = (len(payload) + pe["fa"] - 1) & ~(pe["fa"] - 1)
    assert prox_rsz <= 0x1000, f"Payload exceeds single 4KiB page ({prox_rsz:#x})"

    # Check reloc conflicts at all 4 hook sites
    relocs = collect_relocs(stock, pe)
    for name, call_va, _, _ in HOOKS:
        bad = [r for r in relocs if not (r[0] + r[2] <= call_va or r[0] >= call_va + 4)]
        assert not bad, f"Relocation conflict at hook {name} (0x{call_va:08x}): {bad}"

    # Verify exact stock BL instructions at all 4 hook sites
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    for name, call_va, orig_tgt, _ in HOOKS:
        raw = va_to_raw(pe, call_va)
        exp_bytes = encode_thumb2_bl(call_va, orig_tgt)
        got_bytes = stock[raw : raw + 4]
        assert got_bytes == exp_bytes, (
            f"Hook {name} @ 0x{call_va:08x} bytes mismatch: got {got_bytes.hex()} expected {exp_bytes.hex()}"
        )
        ins = next(md.disasm(got_bytes, call_va))
        assert ins.mnemonic == "bl" and int(ins.op_str[1:], 0) == orig_tgt

    # Build patched image: strip trailing Authenticode cert (at 0xAE00), append .prox section
    patched = bytearray(stock[:EXPECTED_CERT_OFF])
    assert len(patched) == PROX_SEC_RO

    # 1. Patch the 4 BL call sites
    for name, call_va, _, new_tgt in HOOKS:
        raw = va_to_raw(pe, call_va)
        new_bytes = encode_thumb2_bl(call_va, new_tgt)
        patched[raw : raw + 4] = new_bytes
        ins = next(md.disasm(new_bytes, call_va))
        assert ins.mnemonic == "bl" and int(ins.op_str[1:], 0) == new_tgt

    # 2. Expand .data VirtualSize (0x25D0 -> 0x2800) so RVA 0x0B600..0x0B7FF is formally declared BSS
    data_sec = [s for s in pe["secs"] if s[0] == ".data"][0]
    assert data_sec[2] == 0x25D0
    struct.pack_into("<I", patched, data_sec[6] + 8, DATA_NEW_VSZ)

    # 3. Write 9th section header: .prox
    new_hdr_off = pe["so"] + pe["nsec"] * 40
    assert all(b == 0 for b in patched[new_hdr_off : new_hdr_off + 40]), "Section header slot not zero"
    sec_hdr = struct.pack(
        "<8sIIIIIIHHI",
        b".prox\x00\x00\x00",
        len(payload),     # VirtualSize
        PROX_SEC_RVA,     # VirtualAddress
        prox_rsz,         # SizeOfRawData
        PROX_SEC_RO,      # PointerToRawData
        0, 0, 0, 0,
        PROX_SEC_CHARS,   # Characteristics (non-paged R-X code)
    )
    patched[new_hdr_off : new_hdr_off + 40] = sec_hdr

    # 4. Update COFF NumberOfSections, OptionalHeader SizeOfCode, SizeOfImage, clear SecurityDir
    struct.pack_into("<H", patched, pe["pe_off"] + 6, pe["nsec"] + 1)
    struct.pack_into("<I", patched, pe["opt_off"] + 4, pe["sz_code"] + prox_rsz)
    struct.pack_into("<I", patched, pe["opt_off"] + 56, NEW_SIZE_OF_IMAGE)
    struct.pack_into("<II", patched, pe["opt_off"] + 96 + 4 * 8, 0, 0)  # SecurityDir = (0, 0)

    # 5. Append padded .prox section data
    patched.extend(payload)
    patched.extend(b"\x00" * (prox_rsz - len(payload)))
    assert len(patched) == PROX_SEC_RO + prox_rsz

    # 6. Recompute and write PE CheckSum
    new_csum = pe_checksum(bytes(patched))
    struct.pack_into("<I", patched, pe["opt_off"] + 64, new_csum)
    assert pe_checksum(bytes(patched)) == new_csum

    args.out.write_bytes(bytes(patched))
    out_sha = hashlib.sha256(bytes(patched)).hexdigest()

    print("=== qcipcrouter8996.op3_prox.sys PATCH SUMMARY ===")
    print(f"  Stock   : {args.stock} ({len(stock)} B)")
    print(f"            SHA-256  = {stock_sha}")
    print(f"            CheckSum = 0x{pe['csum']:08x}")
    print(f"  Payload : {args.payload} ({len(payload)} B, {n_insns} Thumb-2 insns, 0 VFP/NEON, 0 relocs)")
    print(f"            SHA-256  = {payload_sha}")
    print(f"  Patched : {args.out} ({len(patched)} B)")
    print(f"            SHA-256  = {out_sha}")
    print(f"            CheckSum = 0x{new_csum:08x}")
    print(f"  PE Mods : NumberOfSections 8 -> 9; SizeOfImage 0x12000 -> 0x{NEW_SIZE_OF_IMAGE:x};")
    print(f"            .data VSZ 0x25d0 -> 0x{DATA_NEW_VSZ:x}; SecurityDir -> (0, 0);")
    print(f"            .prox RVA=0x{PROX_SEC_RVA:05x} VSZ=0x{len(payload):x} RO=0x{PROX_SEC_RO:05x} RSZ=0x{prox_rsz:x} CHARS=0x{PROX_SEC_CHARS:08x}")
    print("  Hooks   :")
    for name, call_va, orig_tgt, new_tgt in HOOKS:
        raw = va_to_raw(pe, call_va)
        print(f"    {name:<10} @ 0x{call_va:08x} (raw 0x{raw:05x}): bl 0x{orig_tgt:08x} -> bl 0x{new_tgt:08x}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
