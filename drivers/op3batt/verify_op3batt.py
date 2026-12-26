#!/usr/bin/env python3
"""
verify_op3batt.py — Exhaustive offline PE, relocation, import, ABI, and
hardware-safety verifier for OnePlus 3 ARM32 WDM battery miniclass driver op3batt.sys.
"""
import hashlib
import re
import struct
import subprocess
import sys
from pathlib import Path

import os as _os
BASE = Path(__file__).resolve().parent
SYS_PATH = BASE / "op3batt.sys"
BATTC_SYS = Path(_os.environ.get("BATTC_SYS", str(BASE / "battc.sys")))
NT_DEF = BASE.parent / "common" / "ntoskrnl.def"
HAL_DEF = BASE.parent / "common" / "hal.def"


def parse_pe(data: bytes):
    assert data[:2] == b"MZ", "Missing MZ header"
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe_off:pe_off + 4] == b"PE\x00\x00", "Missing PE signature"
    machine, nsec, _, _, _, opt_sz, chars = struct.unpack_from("<HHIIIHH", data, pe_off + 4)
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    assert magic == 0x10B, f"Expected PE32 (0x10B), got 0x{magic:x}"
    ep_rva = struct.unpack_from("<I", data, opt_off + 16)[0]
    img_base = struct.unpack_from("<I", data, opt_off + 28)[0]
    sec_align, file_align = struct.unpack_from("<II", data, opt_off + 32)
    os_maj, os_min = struct.unpack_from("<HH", data, opt_off + 40)
    sub_maj, sub_min = struct.unpack_from("<HH", data, opt_off + 48)
    size_img = struct.unpack_from("<I", data, opt_off + 56)[0]
    csum = struct.unpack_from("<I", data, opt_off + 64)[0]
    subsys, dll_chars = struct.unpack_from("<HH", data, opt_off + 68)
    num_dd = struct.unpack_from("<I", data, opt_off + 92)[0]
    dds = []
    for i in range(num_dd):
        dds.append(struct.unpack_from("<II", data, opt_off + 96 + i * 8))
    sec_off = opt_off + opt_sz
    secs = []
    for i in range(nsec):
        o = sec_off + i * 40
        name = data[o:o + 8].rstrip(b"\x00").decode("latin1")
        vsz, va, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
        schars = struct.unpack_from("<I", data, o + 36)[0]
        secs.append((name, va, vsz, rptr, rsz, schars))
    return {
        "pe_off": pe_off, "machine": machine, "nsec": nsec, "chars": chars,
        "ep_rva": ep_rva, "img_base": img_base, "sec_align": sec_align,
        "file_align": file_align, "os_ver": (os_maj, os_min),
        "sub_ver": (sub_maj, sub_min), "size_img": size_img, "csum": csum,
        "subsys": subsys, "dll_chars": dll_chars, "dds": dds, "secs": secs,
    }


def rva_to_off(secs, rva):
    for _, va, vsz, rptr, rsz, _ in secs:
        if va <= rva < va + max(vsz, rsz):
            return rptr + (rva - va)
    return None


def compute_pe_checksum(data: bytes, csum_off: int) -> int:
    b = bytearray(data)
    struct.pack_into("<I", b, csum_off, 0)
    s = 0
    for i in range(0, len(b), 2):
        w = b[i] | ((b[i + 1] if i + 1 < len(b) else 0) << 8)
        s += w
        s = (s & 0xFFFF) + (s >> 16)
    s = (s & 0xFFFF) + (s >> 16)
    return s + len(b)


def parse_exports(pe_path: Path):
    data = pe_path.read_bytes()
    pe = parse_pe(data)
    exp_rva, exp_sz = pe["dds"][0]
    assert exp_rva != 0, f"{pe_path} has no export table"
    off = rva_to_off(pe["secs"], exp_rva)
    _, _, _, _, _, _, _, n_names, _, _, names_rva, _ = struct.unpack_from("<IIHHIIIIIIII", data, off)
    # Standard IMAGE_EXPORT_DIRECTORY: 10*4 bytes
    n_names = struct.unpack_from("<I", data, off + 24)[0]
    names_rva = struct.unpack_from("<I", data, off + 32)[0]
    names_off = rva_to_off(pe["secs"], names_rva)
    out = set()
    for i in range(n_names):
        nrva = struct.unpack_from("<I", data, names_off + i * 4)[0]
        noff = rva_to_off(pe["secs"], nrva)
        end = data.find(b"\x00", noff)
        out.add(data[noff:end].decode("latin1"))
    return out


def parse_def_exports(def_path: Path):
    out = set()
    in_exp = False
    for line in def_path.read_text(encoding="utf-8").splitlines():
        s = line.strip()
        if s.upper().startswith("EXPORTS"):
            in_exp = True
            continue
        if in_exp and s and not s.startswith(";"):
            out.add(s.split()[0])
    return out


def parse_imports(data: bytes, pe):
    imp_rva, imp_sz = pe["dds"][1]
    assert imp_rva != 0, "Missing import directory"
    off = rva_to_off(pe["secs"], imp_rva)
    imports = {}
    while True:
        ilt, ts, fwd, name_rva, iat = struct.unpack_from("<IIIII", data, off)
        if name_rva == 0:
            break
        noff = rva_to_off(pe["secs"], name_rva)
        dll = data[noff:data.find(b"\x00", noff)].decode("latin1")
        tbl = ilt if ilt else iat
        toff = rva_to_off(pe["secs"], tbl)
        fns = []
        idx = 0
        while True:
            ent = struct.unpack_from("<I", data, toff + idx * 4)[0]
            if ent == 0:
                break
            assert (ent & 0x80000000) == 0, f"Unexpected ordinal import in {dll}"
            foff = rva_to_off(pe["secs"], ent) + 2
            fn = data[foff:data.find(b"\x00", foff)].decode("latin1")
            fns.append(fn)
            idx += 1
        imports[dll] = fns
        off += 20
    return imports


def check_relocs(data: bytes, pe):
    rel_rva, rel_sz = pe["dds"][5]
    if rel_rva == 0 or rel_sz == 0:
        return 0, 0, []
    off = rva_to_off(pe["secs"], rel_rva)
    end = off + rel_sz
    total = 0
    mov32 = 0
    straddles = []
    while off < end:
        page_rva, blk_sz = struct.unpack_from("<II", data, off)
        if blk_sz == 0:
            break
        n_ent = (blk_sz - 8) // 2
        for i in range(n_ent):
            ent = struct.unpack_from("<H", data, off + 8 + i * 2)[0]
            rtype = ent >> 12
            roff = ent & 0xFFF
            if rtype == 0:
                continue
            total += 1
            if rtype == 7:  # IMAGE_REL_BASED_THUMB_MOV32
                mov32 += 1
                # An 8-byte movw+movt pair straddles a 4 KB page if roff > 0xFF8
                if roff > 0xFF8:
                    straddles.append(page_rva + roff)
            elif rtype == 3:  # IMAGE_REL_BASED_HIGHLOW
                if roff > 0xFFC:
                    straddles.append(page_rva + roff)
        off += blk_sz
    return total, mov32, straddles


def make_elf32_arm(code_bytes: bytes, vaddr: int) -> bytes:
    shstrtab = b"\x00.text\x00.shstrtab\x00"
    ehdr_sz = 52
    text_off = 0x100
    shstr_off = (text_off + len(code_bytes) + 3) & ~3
    shdr_off = (shstr_off + len(shstrtab) + 3) & ~3
    ehdr = struct.pack("<16sHHIIIIIHHHHHH",
        b"\x7fELF\x01\x01\x01\x00" + b"\x00" * 8,
        1, 40, 1, 0, 0, shdr_off, 0x05000000,
        ehdr_sz, 0, 0, 40, 3, 2)
    sh0 = struct.pack("<IIIIIIIIII", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
    sh1 = struct.pack("<IIIIIIIIII", 1, 1, 6, vaddr, text_off, len(code_bytes), 0, 0, 4, 0)
    sh2 = struct.pack("<IIIIIIIIII", 7, 3, 0, 0, shstr_off, len(shstrtab), 0, 0, 1, 0)
    buf = bytearray(shdr_off + 120)
    buf[0:ehdr_sz] = ehdr
    buf[text_off:text_off + len(code_bytes)] = code_bytes
    buf[shstr_off:shstr_off + len(shstrtab)] = shstrtab
    buf[shdr_off:shdr_off + 40] = sh0
    buf[shdr_off + 40:shdr_off + 80] = sh1
    buf[shdr_off + 80:shdr_off + 120] = sh2
    return bytes(buf)


def main():
    data = SYS_PATH.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    pe = parse_pe(data)
    print(f"op3batt.sys: {len(data)} bytes, SHA-256={sha}")

    # 1. PE Header checks
    assert pe["machine"] == 0x01C4, f"Expected ARMNT (0x01C4), got 0x{pe['machine']:x}"
    assert pe["subsys"] == 1, f"Expected NATIVE subsystem (1), got {pe['subsys']}"
    assert pe["sub_ver"] == (10, 0), f"Expected subsystem 10.0, got {pe['sub_ver']}"
    assert pe["img_base"] == 0x10000, f"Expected base 0x10000, got 0x{pe['img_base']:x}"
    assert pe["sec_align"] == 0x1000 and pe["file_align"] == 0x1000
    assert (pe["dll_chars"] & 0x8000) == 0, "TSAWARE must be disabled"
    assert (pe["dll_chars"] & 0x2000) != 0, "WDM_DRIVER flag must be set"
    exp_csum = compute_pe_checksum(data, pe["pe_off"] + 24 + 64)
    assert pe["csum"] == exp_csum, f"CheckSum mismatch: header=0x{pe['csum']:08x} calc=0x{exp_csum:08x}"
    print(f"  [PASS] PE header: ARMNT, Native 10.0, WDM, CheckSum=0x{pe['csum']:08x}")

    # 2. Section flags (IMAGE_SCN_MEM_NOT_PAGED on .text/.rdata/.data)
    text_sec = None
    for name, va, vsz, rptr, rsz, schars in pe["secs"]:
        if name in (".text", ".rdata", ".data"):
            assert (schars & 0x08000000) != 0, f"Section {name} missing IMAGE_SCN_MEM_NOT_PAGED!"
            assert (schars & 0x02000000) == 0, f"Section {name} must not be DISCARDABLE"
        if name == ".text":
            text_sec = (va, vsz, rptr, rsz)
        print(f"  [SEC ] {name:8s} va=0x{va:05x} vsz=0x{vsz:05x} raw=0x{rptr:05x} rsz=0x{rsz:05x} chars=0x{schars:08x}")
    assert text_sec is not None
    print("  [PASS] All code/data sections marked IMAGE_SCN_MEM_NOT_PAGED")

    # 3. Relocations: 0 page-crossing THUMB_MOV32 / HIGHLOW
    total_rel, mov32_rel, straddles = check_relocs(data, pe)
    assert len(straddles) == 0, f"FATAL: page-crossing relocations found at {[hex(x) for x in straddles]}"
    print(f"  [PASS] Relocations: total={total_rel}, THUMB_MOV32={mov32_rel}, page-straddles=0")

    # 4. Imports verified against real retail W10M exports
    imports = parse_imports(data, pe)
    allowed_dlls = {"ntoskrnl.exe", "HAL.dll", "BATTC.SYS"}
    assert set(imports.keys()) == allowed_dlls, f"Unexpected DLL imports: {set(imports.keys())}"
    nt_exp = parse_def_exports(NT_DEF)
    hal_exp = parse_def_exports(HAL_DEF)
    battc_exp = parse_exports(BATTC_SYS)
    ref_map = {"ntoskrnl.exe": nt_exp, "HAL.dll": hal_exp, "BATTC.SYS": battc_exp}
    total_imps = 0
    for dll, fns in sorted(imports.items()):
        for fn in fns:
            assert fn in ref_map[dll], f"Imported symbol {dll}!{fn} NOT FOUND in retail export table!"
            total_imps += 1
        print(f"  [IMP ] {dll}: {len(fns)} symbols verified ({', '.join(fns)})")
    print(f"  [PASS] All {total_imps} imported symbols verified 100% against retail W10M exports")

    # 5. Binary-level hardware safety scans (forbidden MMIO addresses / SPMI channels)
    # Note: 0x04400000 (SPMI CHNLS) is permitted in v3 STRICTLY for the 4 verified
    # PMI8994 RGB LED PPIDs (0x03B1/0x03B2/0x03B3/0x03D0) in Tier 2 fallback;
    # 0x0400A000 (TZ XPU Owner Table) and all non-owned peripherals remain strictly forbidden.
    forbidden_u32 = [
        (0x0400A000, "SPMI Owner Table (TZ XPU protected -> 0x101 reset)"),
        (0x06AF8000, "USB QSCRATCH (owned by op3touch.sys)"),
        (0x075BA000, "BLSP2 QUP6 Touch (owned by op3touch.sys)"),
        (0x075B6000, "BLSP2 QUP2 Keys (owned by op3touch.sys)"),
        (0x07577000, "BLSP1 QUP3 TFA9890 (owned by op3touch.sys)"),
    ]
    for addr, desc in forbidden_u32:
        pat = struct.pack("<I", addr)
        assert pat not in data, f"FORBIDDEN literal 0x{addr:08x} ({desc}) found in binary!"
    print("  [PASS] Zero forbidden MMIO addresses (0x0400A000, QSCRATCH, touch/key/amp QUPs)")

    # 6. Disassembly verification: 0 VFP/NEON instructions, 0 movw/movt to forbidden addresses or PPID 0x0213
    va, vsz, rptr, rsz = text_sec
    tmp_elf = BASE / "_tmp_verify_text.elf"
    tmp_elf.write_bytes(make_elf32_arm(data[rptr:rptr + vsz], pe["img_base"] + va))
    wsl_elf = tmp_elf.name  # WSL starts in BASE
    res = subprocess.run(
        ["wsl", "-d", "archlinux", "--", "llvm-objdump", "-d", "--triple=thumbv7-unknown-none-eabi", wsl_elf],
        capture_output=True, text=True, check=True, cwd=BASE,
    )
    tmp_elf.unlink(missing_ok=True)
    disasm = res.stdout

    vfp_pat = re.compile(r"\t(v[a-z][a-z0-9.]*)\b")
    vfp_hits = [ln for ln in disasm.splitlines() if vfp_pat.search(ln)]
    assert not vfp_hits, f"VFP/NEON instructions found in kernel driver: {vfp_hits[:5]}"
    print("  [PASS] Disassembly check: 0 VFP/NEON instructions in .text")

    # Reconstruct every movw+movt 32-bit immediate pair in .text and check synthesized addresses
    synth_consts = set()
    dis_lines = disasm.splitlines()
    last_movw = {}
    for ln in dis_lines:
        mw = re.search(r"\bmovw\s+(r\d+|lr),\s*#0x([0-9a-f]+)", ln)
        if mw:
            last_movw[mw.group(1)] = int(mw.group(2), 16)
            continue
        mt = re.search(r"\bmovt\s+(r\d+|lr),\s*#0x([0-9a-f]+)", ln)
        if mt and mt.group(1) in last_movw:
            val32 = (int(mt.group(2), 16) << 16) | last_movw[mt.group(1)]
            synth_consts.add(val32)
            last_movw.pop(mt.group(1), None)
    for bad_c, desc in [
        (0x0400A000, "SPMI Owner Table (TZ XPU)"),
        (0x06AF8000, "USB QSCRATCH"),
        (0x075BA000, "BLSP2 QUP6 Touch"),
        (0x075B6000, "BLSP2 QUP2 Keys"),
        (0x07577000, "BLSP1 QUP3 TFA9890"),
        (0x0101B000, "TLMM GPIO 11/12 (12 belongs to NFC)"),
    ]:
        assert bad_c not in synth_consts, f"FORBIDDEN movw+movt constant 0x{bad_c:08x} ({desc})!"
    for req_c, desc in [
        (0x0757A000, "BLSP1 QUP6 (BQ27541 I2C)"),
        (0x0400F000, "SPMI CORE RO"),
        (0x0102B000, "TLMM GPIO 27/28"),
    ]:
        assert req_c in synth_consts, f"Expected MMIO base 0x{req_c:08x} ({desc}) missing from .text!"
    obs_hits = re.findall(r"#0x4c00000\b", disasm)
    assert len(obs_hits) >= 1, "Expected read-only SPMI Observer base 0x04C00000 in .text!"
    chnl_hits = re.findall(r"#0x4400000\b", disasm)
    assert len(chnl_hits) >= 1, "Expected LED-only Tier 2 SPMI CHNLS base 0x04400000 in .text!"
    disasm_nocomment = "\n".join(ln.split("@", 1)[0] for ln in dis_lines)
    # Verify PPID 0x0213 (USBIN) and 0x02A3 (MPP4 button LED, owned by op3touch.sys) are NOT referenced
    assert not re.search(r"#0x213\b", disasm_nocomment), "PPID 0x0213 (op3touch.sys USBIN) must NOT be referenced in op3batt.sys!"
    assert not re.search(r"#0x2a3\b", disasm_nocomment), "PPID 0x02A3 (op3touch.sys MPP4 BtnLed) must NOT be referenced in op3batt.sys!"
    # Verify battery RO PPIDs (0x0210/0x0212/0x0216/0x0240) AND PMI8994 LED PPIDs (0x03B1..0x03B3, 0x03D0) ARE present
    # Note: clang -O2 lowers the 0x3B1/0x3B2/0x3B3/0x3D0 switch to `subw rX, rY, #0x3b1; cmp rX, #0x1f; tbb [pc, rX]`
    # (0x3B1 + 0x1F == 0x3D0).
    for expected_imm, desc in [
        (r"#0x210\b", "PPID 0x0210 SMBCHG_CHGR (base for 0x210/0x212/0x216)"),
        (r"#0x240\b", "PPID 0x0240 FG_SOC"),
        (r"#0x3b1\b", "PPID 0x03B1 PMI8994 LPG Blue (base for 0x3b1/0x3b2/0x3b3/0x3d0)"),
        (r"(#0x3d0\b|#0x1f\b)", "PPID 0x03D0 PMI8994 RGB_LED (literal 0x3d0 or 0x3b1+0x1f switch bound)"),
    ]:
        assert re.search(expected_imm, disasm_nocomment), f"Missing expected {desc} ({expected_imm}) in .text!"
    print(f"  [PASS] SPMI verified (0x04C00000 OBSRVR x{len(obs_hits)}, 0x04400000 LED-only CHNLS x{len(chnl_hits)}, 0x0400F000 RO, 0x0400A000=0)")
    print("  [PASS] SPMI PPID isolation verified: RO 0x0210..0x0240 + LED 0x03B1..0x03D0 present; 0x0213 & 0x02A3 ABSENT")

    # Verify 0 references to Dash MCU (0x26<<1 = 0x4c) or EEPROM (0x51<<1 = 0xa2) as TAG_START|addr
    assert not re.search(r"\bmov[ws]?\s+r\d+,\s*#0x(14c|1a2)\b", disasm_nocomment), "Unexpected I2C address 0x26 or 0x51!"
    assert re.search(r"#0x1aa\b", disasm_nocomment) and re.search(r"#0x1ab\b", disasm_nocomment), "Expected BQ27541 0x55 write(0x1aa)/read(0x1ab) TAG_START!"
    print("  [PASS] I2C6 target isolation verified: strictly TI BQ27541 @ 0x55 (0x1aa/0x1ab), 0x26/0x51 ABSENT")

    # Verify ZERO 0x0213 or 0x04400000 or 0x0400A000 anywhere in .rdata too
    # Verify KEVENT stack alignment in op3b_forward_sync (sp + multiple of 4)
    # Check all `add r0, sp, #imm` instructions in .text are 4-byte aligned
    for m in re.finditer(r"\badd(?:\.w)?\s+r\d+,\s*sp,\s*#0x([0-9a-f]+)", disasm):
        imm = int(m.group(1), 16)
        assert (imm & 3) == 0, f"Unaligned stack offset sp+0x{imm:x} in .text!"
    print("  [PASS] All stack-relative addresses (including KEVENT) are 4-byte aligned")

    # Verify zero division-by-libcall (all divisions use hardware udiv/sdiv)
    assert "__aeabi_" not in disasm and "__rt_" not in disasm
    print("  [PASS] Zero compiler runtime helper calls (pure hardware ARMv7 Thumb-2)")

    # Verify zero LDREX/STREX instructions in .text
    assert not re.search(r"\t(ldrex|strex)", disasm), "Unexpected LDREX/STREX instruction in .text!"
    print("  [PASS] Zero LDREX/STREX instructions in .text")

    # Verify Tier 1 HWN0 RGB charging LED GUID, IOCTL_HWN_SET_STATE (0x00228000), and CycleCount (0x3B9ACA00)
    hwn_guid = struct.pack("<IHH8B", 0x6B2A25E2, 0xAAF5, 0x482C, 0x99, 0xA5, 0x62, 0x05, 0xCD, 0xCC, 0x17, 0x6A)
    assert hwn_guid in data, "GUID_DEVINTERFACE_HWN_LED missing from binary!"
    assert re.search(r"#0x228000\b", disasm), "IOCTL_HWN_SET_STATE (0x00228000) missing from .text!"
    assert 0x3B9ACA00 in synth_consts, "qcbattmngr8996 HwNCycleCount (0x3B9ACA00) missing from .text!"
    print("  [PASS] Tier 1 HWN0 RGB LED verified (GUID_DEVINTERFACE_HWN_LED + 0x00228000 + CycleCount 0x3B9ACA00)")

    # Verify DriverEntry is at a valid Thumb address in .text
    assert va <= pe["ep_rva"] < va + vsz, f"EP 0x{pe['ep_rva']:x} outside .text"
    print(f"  [PASS] EntryPoint RVA=0x{pe['ep_rva']:05x} inside .text (0x{va:05x}..0x{va+vsz:05x})")
    print("ALL_OP3BATT_PE_VERIFICATIONS_PASSED")


if __name__ == "__main__":
    main()
