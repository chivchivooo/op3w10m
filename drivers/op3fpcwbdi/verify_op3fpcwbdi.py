#!/usr/bin/env python3
"""
verify_op3fpcwbdi.py — Exhaustive offline PE, relocation, import, disassembly,
ABI, and hardware-safety verifier for OnePlus 3 ARM32 Stage-2 WDM WBDI driver op3fpcwbdi.sys.
"""
import hashlib
import re
import struct
import subprocess
import sys
from pathlib import Path

BASE = Path(__file__).resolve().parent
DEFAULT_SYS = BASE / "op3fpcwbdi.sys"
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
    dds = [struct.unpack_from("<II", data, opt_off + 96 + i * 8) for i in range(num_dd)]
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
    imp_rva, _ = pe["dds"][1]
    assert imp_rva != 0, "Missing import directory"
    off = rva_to_off(pe["secs"], imp_rva)
    imports = {}
    while True:
        ilt, _, _, name_rva, iat = struct.unpack_from("<IIIII", data, off)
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
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH",
        b"\x7fELF\x01\x01\x01\x00" + b"\x00" * 8,
        1, 40, 1, 0, 0, shdr_off, 0x05000000,
        ehdr_sz, 0, 0, 40, 3, 2,
    )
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
    sys_path = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_SYS
    data = sys_path.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    pe = parse_pe(data)
    print(f"{sys_path.name}: {len(data)} bytes, SHA-256={sha}")

    # 1. PE header checks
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

    # 3. Relocations: 0 page-straddling THUMB_MOV32 / HIGHLOW
    total_rel, mov32_rel, straddles = check_relocs(data, pe)
    assert len(straddles) == 0, f"FATAL: page-crossing relocations at {[hex(x) for x in straddles]}"
    print(f"  [PASS] Relocations: total={total_rel}, THUMB_MOV32={mov32_rel}, page-straddles=0")

    # 4. Retail W10M imports verified 100% + Stage-2 required imports
    imports = parse_imports(data, pe)
    allowed_dlls = {"ntoskrnl.exe", "HAL.dll"}
    assert set(imports.keys()).issubset(allowed_dlls), f"Unexpected DLL imports: {set(imports.keys())}"
    ref_map = {"ntoskrnl.exe": parse_def_exports(NT_DEF), "HAL.dll": parse_def_exports(HAL_DEF)}
    all_fns = set()
    total_imps = 0
    for dll, fns in sorted(imports.items()):
        for fn in fns:
            assert fn in ref_map[dll], f"Imported symbol {dll}!{fn} NOT FOUND in retail export table!"
            all_fns.add(fn)
            total_imps += 1
        print(f"  [IMP ] {dll}: {len(fns)} symbols verified ({', '.join(fns)})")
    for req_fn in [
        "MmAllocateContiguousMemorySpecifyCache",
        "MmFreeContiguousMemorySpecifyCache",
        "MmGetPhysicalAddress",
        "IoAcquireCancelSpinLock",
        "IoReleaseCancelSpinLock",
        "ExAllocatePoolWithTag",
        "ExFreePoolWithTag",
        "KeClearEvent",
        "KeWaitForMultipleObjects",
        "PoRegisterPowerSettingCallback",
        "PoUnregisterPowerSettingCallback",
    ]:
        assert req_fn in all_fns, f"Missing expected Stage-2/Phase-1 import {req_fn}!"
    print(f"  [PASS] All {total_imps} imported symbols (incl. Stage-2 DMA + cancel + Phase-1 display-off APIs) verified 100% retail")

    # 5. Binary-level hardware isolation checks (ZERO SPMI / USB / Touch / Key / Amp / Battery / Display GPIO26)
    forbidden_u32 = [
        (0x0400A000, "SPMI Owner Table (TZ XPU protected)"),
        (0x04400000, "SPMI CHNLS (not used by fingerprint)"),
        (0x04C00000, "SPMI OBSRVR (not used by fingerprint)"),
        (0x0400F000, "SPMI CORE (not used by fingerprint)"),
        (0x06AF8000, "USB QSCRATCH (owned by op3touch.sys)"),
        (0x075BA000, "BLSP2 QUP6 Touch (owned by op3touch.sys)"),
        (0x075B6000, "BLSP2 QUP2 Keys/NFC"),
        (0x07577000, "BLSP1 QUP3 TFA9890 Amp"),
        (0x0757A000, "BLSP1 QUP6 BQ27541 Battery"),
        (0x0102A000, "TLMM GPIO 26 Display TE (must stay untouched!)"),
    ]
    for addr, desc in forbidden_u32:
        assert struct.pack("<I", addr) not in data, f"FORBIDDEN literal 0x{addr:08x} ({desc}) in binary!"
    print("  [PASS] Zero forbidden MMIO literals (SPMI, USB, Touch/Key/Amp/Battery QUPs, Display GPIO26)")

    # 6. Disassembly checks
    va, vsz, rptr, rsz = text_sec
    tmp_elf = BASE / "_tmp_verify_fpc_text.elf"
    tmp_elf.write_bytes(make_elf32_arm(data[rptr:rptr + vsz], pe["img_base"] + va))
    wsl_elf = "/tmp/_tmp_verify_fpc_text.elf"
    res = subprocess.run(
        ["wsl", "-d", "archlinux", "--", "llvm-objdump", "-d", "--triple=thumbv7-unknown-none-eabi", wsl_elf],
        capture_output=True, text=True, check=True,
    )
    tmp_elf.unlink(missing_ok=True)
    disasm = res.stdout
    dis_lines = disasm.splitlines()

    vfp_hits = [ln for ln in dis_lines if re.search(r"\t(v[a-z][a-z0-9.]*)\b", ln)]
    assert not vfp_hits, f"VFP/NEON instructions found: {vfp_hits[:5]}"
    assert not re.search(r"\t(ldrex|strex)", disasm), "Unexpected LDREX/STREX instruction in .text!"
    assert "__aeabi_" not in disasm and "__rt_" not in disasm, "Compiler runtime libcall in .text!"
    for m in re.finditer(r"\badd(?:\.w)?\s+r\d+,\s*sp,\s*#0x([0-9a-f]+)", disasm):
        imm = int(m.group(1), 16)
        assert (imm & 3) == 0, f"Unaligned stack offset sp+0x{imm:x} in .text!"
    print("  [PASS] Disassembly: 0 VFP/NEON, 0 LDREX/STREX, 0 compiler libcalls, all stack offsets 4B-aligned")

    # Reconstruct movw+movt pairs AND add.w base+imm offsets
    synth_consts = set()
    reg_vals = {}
    last_movw = {}
    for ln in dis_lines:
        mw = re.search(r"\bmovw\s+(r\d+|lr),\s*#0x([0-9a-f]+)", ln)
        if mw:
            last_movw[mw.group(1)] = int(mw.group(2), 16)
            continue
        mt = re.search(r"\bmovt\s+(r\d+|lr),\s*#0x([0-9a-f]+)", ln)
        if mt and mt.group(1) in last_movw:
            val32 = (int(mt.group(2), 16) << 16) | last_movw.pop(mt.group(1))
            synth_consts.add(val32)
            reg_vals[mt.group(1)] = val32
            continue
        ad = re.search(r"\badd(?:\.w)?\s+(r\d+|lr),\s*(r\d+|lr),\s*#0x([0-9a-f]+)", ln)
        if ad and ad.group(2) in reg_vals:
            val32 = (reg_vals[ad.group(2)] + int(ad.group(3), 16)) & 0xFFFFFFFF
            synth_consts.add(val32)
            continue
        mv = re.search(r"\bmov(?:\.w|s)?\s+(r\d+|lr),\s*#0x([0-9a-f]+)", ln)
        if mv:
            v = int(mv.group(2), 16)
            synth_consts.add(v)
            reg_vals[mv.group(1)] = v

    for bad_c, desc in forbidden_u32:
        assert bad_c not in synth_consts, f"FORBIDDEN synthesized constant 0x{bad_c:08x} ({desc})!"

    for req_c, desc in [
        (0x0101E000, "TLMM GPIO 14 (1V8_EN)"),
        (0x01029000, "TLMM GPIO 25 (ID0)"),
        (0x01066000, "TLMM GPIO 86 (RESET)"),
        (0x0106F000, "TLMM GPIO 95 (IRQ)"),
        (0x0109F000, "TLMM GPIO 143 (ID1)"),
        (0x00568004, "IOCTL_TR_EXECUTE_FUNCTION"),
        (0x00442014, "IOCTL_HP_FPC_TZ_BRIDGE Stage-2 translator"),
        (0x00442040, "IOCTL_OP3FPC_GET_PROBE_INFO"),
        (0x00442044, "IOCTL_OP3FPC_SEND_TA_CMD"),
        (0x33504F44, "OP3F_DB_META_MAGIC ('DOP3')"),
        (0x6A09E667, "SHA-256 IV[0] (HAT + WinBio HMAC)"),
    ]:
        assert req_c in synth_consts or struct.pack("<I", req_c) in data, f"Missing expected 0x{req_c:08x} ({desc})!"

    assert re.search(r"#0x440000\b", disasm), "Missing WBDI FILE_DEVICE_BIOMETRIC switch base 0x00440000!"
    assert re.search(r"#0x62c\b", disasm), "Missing WINBIO_SENSOR_ATTRIBUTES size 0x62C!"
    assert re.search(r"#0x300000\b", disasm), "Missing GCC base 0x00300000 in .text!"
    print("  [PASS] Verified FPC1020 TLMM GPIOs, GCC BLSP1, QcTrEE 0x00568004, WBDI, Stage-2 0x00442014, SHA-256 & DOP3")

    # 7. Verify GUIDs in binary
    wbdi_guid = struct.pack("<IHH8B", 0xE2B5183A, 0x99EA, 0x4CC3, 0xAD, 0x6B, 0x80, 0xCA, 0x8D, 0x71, 0x5B, 0x80)
    fpc_guid = struct.pack("<IHH8B", 0x2A51AA84, 0x2DFF, 0x468C, 0x96, 0x29, 0xB5, 0x01, 0x03, 0xB9, 0x69, 0xD9)
    disp_guid = struct.pack("<IHH8B", 0x6FE69556, 0x704A, 0x47A0, 0x8F, 0x24, 0xC2, 0x8D, 0x93, 0x6F, 0xDA, 0x47)
    assert wbdi_guid in data, "GUID_DEVINTERFACE_BIOMETRIC_READER missing from binary!"
    assert fpc_guid in data, "QcTrEE fpctzapp SecureService GUID {2A51AA84-...} missing from binary!"
    assert disp_guid in data, "GUID_CONSOLE_DISPLAY_STATE {6FE69556-...} missing from binary!"
    print("  [PASS] Verified GUID_DEVINTERFACE_BIOMETRIC_READER + QcTrEE fpctzapp.mbn + GUID_CONSOLE_DISPLAY_STATE")

    # 8. EntryPoint in .text
    assert va <= pe["ep_rva"] < va + vsz, f"EntryPoint 0x{pe['ep_rva']:x} outside .text"
    print(f"  [PASS] EntryPoint RVA=0x{pe['ep_rva']:05x} inside .text (0x{va:05x}..0x{va+vsz:05x})")
    print("ALL_OP3FPCWBDI_PE_VERIFICATIONS_PASSED")


if __name__ == "__main__":
    main()
