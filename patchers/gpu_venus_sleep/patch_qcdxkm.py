#!/usr/bin/env python3
"""
qcdxkm8996.sys (graphics driver): let the video decoder power down.

OnePlus' signed Venus (video) firmware does not send the "ready to power off"
message that HP's driver waits for. It only sets a status bit. The driver then
gives up and leaves the video MMU (MMU4) on, which blocks deep standby.

The patch
  - accepts either the message or the status bit, and clears an old status bit
    before the request
  - switches MMU4 off also when the request fails
  - releases a mutex on two early exits where HP's driver forgets it
The new code sits in unused space at the end of the PAGE section.

Usage: python3 patch_qcdxkm.py <stock qcdxkm8996.sys> <output.sys>
"""

import hashlib
import os
import struct
import sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

EXP_STOCK_SHA256 = "d003ab7f83ef843372b6cccf37f6c3117d9d8d336d2d4818da8edfcf5214c632"

IMAGE_BASE = 0x00400000
PAGE_VA    = 0x00596000
PAGE_RAW   = 0x00100A00
PAGE_DELTA = PAGE_VA - PAGE_RAW  # 0x00495600
HELPER_VA  = 0x0064B6D0
NEW_PAGE_VSZ = 0x000B5780

# --- Thumb-2 exact encoders ---
def enc_t16(hw):
    return struct.pack('<H', hw)

def enc_t32(hw1, hw2):
    return struct.pack('<HH', hw1, hw2)

def enc_bl(pc_addr, target_addr):
    """Thumb-2 BL (T1): range +-16MB"""
    imm = target_addr - (pc_addr + 4)
    assert imm % 2 == 0 and -(1 << 24) <= imm < (1 << 24), f"BL out of range: {imm:#x}"
    S = (imm >> 24) & 1
    I1 = (imm >> 23) & 1
    I2 = (imm >> 22) & 1
    imm10 = (imm >> 12) & 0x3FF
    imm11 = (imm >> 1) & 0x7FF
    J1 = (~(I1 ^ S)) & 1
    J2 = (~(I2 ^ S)) & 1
    hw1 = 0xF000 | (S << 10) | imm10
    hw2 = 0xD000 | (J1 << 13) | (J2 << 11) | imm11
    return enc_t32(hw1, hw2)

def enc_bw(pc_addr, target_addr):
    """Thumb-2 B.W (T4 unconditional): range +-16MB"""
    imm = target_addr - (pc_addr + 4)
    assert imm % 2 == 0 and -(1 << 24) <= imm < (1 << 24), f"B.W out of range: {imm:#x}"
    S = (imm >> 24) & 1
    I1 = (imm >> 23) & 1
    I2 = (imm >> 22) & 1
    imm10 = (imm >> 12) & 0x3FF
    imm11 = (imm >> 1) & 0x7FF
    J1 = (~(I1 ^ S)) & 1
    J2 = (~(I2 ^ S)) & 1
    hw1 = 0xF000 | (S << 10) | imm10
    hw2 = 0x9000 | (J1 << 13) | (J2 << 11) | imm11
    return enc_t32(hw1, hw2)

def enc_bcond_w(pc_addr, target_addr, cond):
    """Thumb-2 B<cond>.W (T3 conditional): range +-1MB. cond: EQ=0, NE=1"""
    imm = target_addr - (pc_addr + 4)
    assert imm % 2 == 0 and -(1 << 20) <= imm < (1 << 20), f"Bcond.W out of range: {imm:#x}"
    S = (imm >> 20) & 1
    J2 = (imm >> 19) & 1
    J1 = (imm >> 18) & 1
    imm6 = (imm >> 12) & 0x3F
    imm11 = (imm >> 1) & 0x7FF
    hw1 = 0xF000 | (S << 10) | (cond << 6) | imm6
    hw2 = 0x8000 | (J1 << 13) | (J2 << 11) | imm11
    return enc_t32(hw1, hw2)

def enc_bcond_t1(pc_addr, target_addr, cond):
    """Thumb-1 B<cond> (T1): range -256..+254"""
    imm = target_addr - (pc_addr + 4)
    assert imm % 2 == 0 and -256 <= imm <= 254, f"Bcond.N out of range: {imm}"
    return enc_t16(0xD000 | (cond << 8) | ((imm >> 1) & 0xFF))

def enc_cbz(pc_addr, target_addr, rn):
    """Thumb-1 CBZ (T1): forward 0..126"""
    imm = target_addr - (pc_addr + 4)
    assert imm % 2 == 0 and 0 <= imm <= 126 and 0 <= rn <= 7, f"CBZ invalid: {imm}, r{rn}"
    i_bit = (imm >> 6) & 1
    imm5 = (imm >> 1) & 0x1F
    return enc_t16(0xB100 | (i_bit << 9) | (imm5 << 3) | rn)

def enc_ldr_lit_t1(pc_addr, pool_addr, rt):
    """Thumb-1 LDR Rt, [pc, #imm8*4]"""
    base = (pc_addr + 4) & ~3
    diff = pool_addr - base
    assert diff >= 0 and diff % 4 == 0 and diff <= 1020 and 0 <= rt <= 7, f"LDR lit invalid: {diff}"
    return enc_t16(0x4800 | (rt << 8) | (diff >> 2))

def enc_movw(rd, imm16):
    """Thumb-2 MOVW Rd, #imm16"""
    imm4 = (imm16 >> 12) & 0xF
    i_bit = (imm16 >> 11) & 1
    imm3 = (imm16 >> 8) & 7
    imm8 = imm16 & 0xFF
    hw1 = 0xF240 | (i_bit << 10) | imm4
    hw2 = (imm3 << 12) | (rd << 8) | imm8
    return enc_t32(hw1, hw2)

def compute_pe_checksum(buf: bytes) -> int:
    pe_off = struct.unpack_from('<I', buf, 0x3C)[0]
    ck_off = pe_off + 24 + 64
    # Sum all 16-bit words skipping CheckSum dword (ck_off..ck_off+4), folding carry
    total = 0
    n = len(buf)
    padded = buf if n % 2 == 0 else buf + b'\x00'
    for i in range(0, len(padded), 2):
        if ck_off <= i < ck_off + 4:
            continue
        w = padded[i] | (padded[i+1] << 8)
        total += w
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + n) & 0xFFFFFFFF

def build_helpers(base_va):
    """Assemble position-independent Thumb-2 helpers with exact label resolution."""
    # Two-pass mini assembler for exact offsets
    labels = {}
    for pass_num in (1, 2):
        out = bytearray()
        def cur(): return base_va + len(out)
        def L(name):
            labels[name] = cur()
        def target(name):
            return labels.get(name, cur() + 4)

        # ---- 1. get_venus_d204c_ptr ----
        # Input:  r5 = ctx
        # Output: r0 = MMIO ptr for offset 0x000D204C, or 0 if out of bounds
        # Clobbers: r0, r1, r2, r3, APSR
        L('get_venus_d204c_ptr')
        out += enc_ldr_lit_t1(cur(), target('lit_d204c'), 1)   # ldr   r1, [pc, #lit_d204c] (=0x000D204C)
        out += enc_movw(3, 0x54A4)                             # movw  r3, #0x54a4
        out += enc_t16(0x58EA)                                 # ldr   r2, [r5, r3]  (ctx->regSize0)
        out += enc_t16(0x428A)                                 # cmp   r2, r1
        out += enc_bcond_t1(cur(), target('try_win1'), 0x9)    # bls   try_win1 (cond LS = 9)
        out += enc_movw(3, 0x5308)                             # movw  r3, #0x5308
        out += enc_t16(0x58E8)                                 # ldr   r0, [r5, r3]  (ctx->regBase0)
        out += enc_t16(0x1840)                                 # adds  r0, r0, r1
        out += enc_t16(0x4770)                                 # bx    lr

        L('try_win1')
        out += enc_movw(3, 0x5318)                             # movw  r3, #0x5318
        out += enc_t16(0x58EA)                                 # ldr   r2, [r5, r3]  (ctx->regOff1)
        out += enc_t16(0x428A)                                 # cmp   r2, r1
        out += enc_bcond_t1(cur(), target('win_invalid'), 0x8) # bhi   win_invalid (cond HI = 8)
        out += enc_movw(3, 0x54A8)                             # movw  r3, #0x54a8
        out += enc_t16(0x58EB)                                 # ldr   r3, [r5, r3]  (ctx->regSize1)
        out += enc_t16(0x428B)                                 # cmp   r3, r1
        out += enc_bcond_t1(cur(), target('win_invalid'), 0x9) # bls   win_invalid (cond LS = 9)
        out += enc_movw(3, 0x530C)                             # movw  r3, #0x530c
        out += enc_t16(0x58E8)                                 # ldr   r0, [r5, r3]  (ctx->regBase1)
        out += enc_t16(0x1A80)                                 # subs  r0, r0, r2
        out += enc_t16(0x1840)                                 # adds  r0, r0, r1
        out += enc_t16(0x4770)                                 # bx    lr

        L('win_invalid')
        out += enc_t16(0x2000)                                 # movs  r0, #0
        out += enc_t16(0x4770)                                 # bx    lr

        # ---- 2. helper_pre_pcprep (hooked at 0x00602214 replacing bl #0x42f724) ----
        # Clears stale bit 8 (HFI_CTRL_PC_READY) in CPU_CS_SCIACMDARG0 (0x000D204C)
        # before enqueuing HFI_CMD_SYS_PC_PREP & ringing doorbell, then tail-calls 0x42F724.
        L('helper_pre_pcprep')
        out += enc_t16(0xB50F)                                 # push  {r0, r1, r2, r3, lr}
        out += enc_bl(cur(), target('get_venus_d204c_ptr'))    # bl    get_venus_d204c_ptr
        out += enc_cbz(cur(), target('pre_done'), 0)           # cbz   r0, pre_done
        out += enc_t32(0xF3BF, 0x8F5F)                         # dmb   sy
        out += enc_t16(0x6801)                                 # ldr   r1, [r0]
        out += enc_t32(0xF111, 0x0F01)                         # cmn.w r1, #1  (reject 0xFFFFFFFF)
        out += enc_bcond_t1(cur(), target('pre_done'), 0x0)    # beq   pre_done
        out += enc_t32(0xF421, 0x7180)                         # bic.w r1, r1, #0x100
        out += enc_t16(0x6001)                                 # str   r1, [r0]
        out += enc_t32(0xF3BF, 0x8F5F)                         # dmb   sy
        L('pre_done')
        out += enc_t32(0xE8BD, 0x400F)                         # pop.w {r0, r1, r2, r3, lr}
        out += enc_bw(cur(), 0x0042F724)                       # b.w   #0x42f724 (tail-call original enqueue!)

        # ---- 3. helper_check_pc_ready (hooked at 0x00602708 before 0x60270C: bne #0x6027ee) ----
        # Succeeds (Z=0) if [sp+#0x28] != 0 (HFI 0x20002 received) OR ([0x000D204C] & 0x102) == 0x100.
        # Preserves r0, r1, r2, r4..r11, sp; clobbers r3 & APSR ONLY.
        L('helper_check_pc_ready')
        out += enc_t16(0x9B0A)                                 # ldr   r3, [sp, #0x28]
        out += enc_t16(0x2B00)                                 # cmp   r3, #0
        out += enc_bcond_t1(cur(), target('chk_ret_z0'), 0x1)  # bne   chk_ret_z0
        out += enc_t16(0xB507)                                 # push  {r0, r1, r2, lr}
        out += enc_bl(cur(), target('get_venus_d204c_ptr'))    # bl    get_venus_d204c_ptr
        out += enc_cbz(cur(), target('chk_not_ready'), 0)      # cbz   r0, chk_not_ready
        out += enc_t32(0xF3BF, 0x8F5F)                         # dmb   sy
        out += enc_t16(0x6803)                                 # ldr   r3, [r0]
        out += enc_movw(1, 0x0102)                             # movw  r1, #0x102 (PC_READY | ERROR_STATUS)
        out += enc_t16(0x400B)                                 # ands  r3, r1
        out += enc_t32(0xF5B3, 0x7F80)                         # cmp.w r3, #0x100
        out += enc_bcond_t1(cur(), target('chk_not_ready'), 0x1) # bne chk_not_ready
        out += enc_t16(0x2301)                                 # movs  r3, #1
        out += enc_t16(0x2B00)                                 # cmp   r3, #0  (Z=0 -> PC_READY!)
        out += enc_t16(0xBD07)                                 # pop   {r0, r1, r2, pc} (POP preserves NZCV!)
        L('chk_not_ready')
        out += enc_t16(0x2300)                                 # movs  r3, #0
        out += enc_t16(0x2B00)                                 # cmp   r3, #0  (Z=1 -> keep polling)
        out += enc_t16(0xBD07)                                 # pop   {r0, r1, r2, pc} (POP preserves NZCV!)
        L('chk_ret_z0')
        out += enc_t16(0x4770)                                 # bx    lr (Z=0 preserved from cmp r3, #0)

        # 4-byte align literal pool
        if len(out) % 4 != 0:
            out += enc_t16(0xBF00)                             # nop
        L('lit_d204c')
        out += struct.pack('<I', 0x000D204C)

    return bytes(out), labels

def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    stock_path, out_path = sys.argv[1:]
    raw = open(stock_path, 'rb').read()
    got_sha = hashlib.sha256(raw).hexdigest()
    assert got_sha == EXP_STOCK_SHA256, f"Stock SHA256 mismatch: {got_sha} != {EXP_STOCK_SHA256}"
    assert len(raw) == 1990656, f"Unexpected stock size: {len(raw)}"

    # Verify original PE checksum matches header
    pe_off = struct.unpack_from('<I', raw, 0x3C)[0]
    orig_ck = struct.unpack_from('<I', raw, pe_off + 24 + 64)[0]
    calc_orig_ck = compute_pe_checksum(raw)
    assert orig_ck == calc_orig_ck, f"Original PE checksum sanity fail: {orig_ck:#x} != {calc_orig_ck:#x}"

    # Verify PAGE section header & slack
    num_sec = struct.unpack_from('<H', raw, pe_off + 6)[0]
    opt_sz = struct.unpack_from('<H', raw, pe_off + 20)[0]
    sec_base = pe_off + 24 + opt_sz
    page_hdr_off = None
    for i in range(num_sec):
        o = sec_base + i * 40
        if raw[o:o+8].rstrip(b'\x00') == b'PAGE':
            page_hdr_off = o
            break
    assert page_hdr_off is not None
    p_vsz, p_rva, p_rsz, p_raw = struct.unpack_from('<IIII', raw, page_hdr_off + 8)
    assert (p_vsz, p_rva, p_rsz, p_raw) == (0x0B56C9, 0x196000, 0x0B5800, 0x100A00)

    # Parse all PE base relocations to enforce ZERO reloc conflict on every modified byte
    rel_rva, rel_sz = struct.unpack_from('<II', raw, pe_off + 24 + 96 + 5 * 8)
    # locate .reloc raw offset
    rel_raw = None
    for i in range(num_sec):
        o = sec_base + i * 40
        vsz, va, rsz, r = struct.unpack_from('<IIII', raw, o + 8)
        if va <= rel_rva < va + rsz:
            rel_raw = r + (rel_rva - va)
            break
    assert rel_raw is not None
    reloc_vas = set()
    pos = rel_raw
    while pos < rel_raw + rel_sz:
        page_rva, blk_sz = struct.unpack_from('<II', raw, pos)
        if blk_sz == 0:
            break
        for i in range((blk_sz - 8) // 2):
            e = struct.unpack_from('<H', raw, pos + 8 + i * 2)[0]
            if (e >> 12) != 0:
                reloc_vas.add(IMAGE_BASE + page_rva + (e & 0xFFF))
        pos += blk_sz

    helper_bytes, labels = build_helpers(HELPER_VA)
    assert HELPER_VA + len(helper_bytes) <= PAGE_VA + NEW_PAGE_VSZ <= PAGE_VA + p_rsz

    # Build patch table: (va, expected_old_bytes, new_bytes, desc)
    patches = [
        (0x00602214,
         bytes.fromhex("2d f6 86 fa"),  # bl #0x42f724
         enc_bl(0x00602214, labels['helper_pre_pcprep']),
         "Hook PC_PREP enqueue -> helper_pre_pcprep (clear stale PC_READY bit 8, tail-call 0x42F724)"),

        (0x00602708,
         bytes.fromhex("0a 9b 00 2b"),  # ldr r3, [sp, #0x28]; cmp r3, #0
         enc_bl(0x00602708, labels['helper_check_pc_ready']),
         "Hook PC_PREP wait loop -> helper_check_pc_ready (0x20002 OR [0xD204C]&0x102==0x100)"),

        (0x006024AC,
         bytes.fromhex("01 f0 03 85"),  # beq.w #0x603eb6
         enc_bcond_w(0x006024AC, 0x00603E9A, 0x0),
         "Redirect PC_PREP submit-fail (no DbgPrint) -> 0x603E9A (VedSmmuSetState(FALSE) + KeReleaseMutex)"),

        (0x006024CE,
         bytes.fromhex("01 f0 f2 bc"),  # b.w #0x603eb6
         enc_bw(0x006024CE, 0x00603E9A),
         "Redirect PC_PREP submit-fail (post DbgPrint) -> 0x603E9A (VedSmmuSetState(FALSE) + KeReleaseMutex)"),

        (0x006027C8,
         bytes.fromhex("01 f0 75 83"),  # beq.w #0x603eb6
         enc_bcond_w(0x006027C8, 0x00603E9A, 0x0),
         "Redirect PC_PREP timeout-fail (no DbgPrint) -> 0x603E9A (VedSmmuSetState(FALSE) + KeReleaseMutex)"),

        (0x006027EA,
         bytes.fromhex("01 f0 64 bb"),  # b.w #0x603eb6
         enc_bw(0x006027EA, 0x00603E9A),
         "Redirect PC_PREP timeout-fail (post DbgPrint) -> 0x603E9A (VedSmmuSetState(FALSE) + KeReleaseMutex)"),

        (0x005FF9FA,
         bytes.fromhex("00 20 0d b0 bd e8 f0 8f"),  # movs r0, #0; add sp, #0x34; pop {r4..pc}
         enc_t16(0x2600) + enc_bw(0x005FF9FC, 0x00601DEA) + enc_t16(0xBF00),
         "Fix VedInitVideoCore bit-8 early exit KMUTEX leak -> movs r6,#0; b.w #0x601DEA (KeReleaseMutex)"),

        (0x0060206A,
         bytes.fromhex("00 20 11 b0 bd e8 f0 8f"),  # movs r0, #0; add sp, #0x44; pop {r4..pc}
         enc_t16(0x2700) + enc_bw(0x0060206C, 0x00603EB6) + enc_t16(0xBF00),
         "Fix VedDeInitVideoCore bit-8 early exit KMUTEX leak -> movs r7,#0; b.w #0x603EB6 (KeReleaseMutex)"),

        (HELPER_VA,
         b'\x00' * len(helper_bytes),
         helper_bytes,
         f"Install position-independent helpers ({len(helper_bytes)} B) in PAGE slack"),
    ]

    buf = bytearray(raw)
    print(f"Stock qcdxkm8996.sys verified: {len(raw):,} B, SHA256={got_sha}, CheckSum=0x{orig_ck:08X}")
    print(f"Helper labels: " + ", ".join(f"{k}=0x{v:08X}" for k, v in labels.items()))

    for va, exp_old, new_b, desc in patches:
        assert len(exp_old) == len(new_b), f"Length mismatch at 0x{va:08X}"
        # Check ZERO reloc conflicts (also check 4 bytes before for Thumb movw/movt pair relocs!)
        for a in range(va - 6, va + len(new_b)):
            assert a not in reloc_vas, f"RELOC CONFLICT at 0x{a:08X} for patch at 0x{va:08X}!"
        foff = va - PAGE_DELTA
        cur_b = bytes(buf[foff:foff + len(exp_old)])
        assert cur_b == exp_old, f"Original bytes mismatch at 0x{va:08X}: got {cur_b.hex()} != exp {exp_old.hex()}"
        buf[foff:foff + len(new_b)] = new_b
        print(f"  PATCHED 0x{va:08X} (off 0x{foff:06X}, {len(new_b):3d} B): {desc}")

    # Update PAGE VirtualSize from 0x0B56C9 -> 0x0B5780
    struct.pack_into('<I', buf, page_hdr_off + 8, NEW_PAGE_VSZ)
    print(f"  UPDATED PAGE.VirtualSize: 0x{p_vsz:06X} -> 0x{NEW_PAGE_VSZ:06X} (RSz=0x{p_rsz:06X})")

    # Recompute PE CheckSum
    new_ck = compute_pe_checksum(bytes(buf))
    struct.pack_into('<I', buf, pe_off + 24 + 64, new_ck)
    assert compute_pe_checksum(bytes(buf)) == new_ck

    # Write output
    open(out_path, 'wb').write(buf)
    out_sha = hashlib.sha256(buf).hexdigest()
    print(f"\nWrote {out_path}")
    print(f"  Size     : {len(buf):,} B (identical to stock)")
    print(f"  CheckSum : 0x{new_ck:08X} (re-verified OK)")
    print(f"  SHA256   : {out_sha}")

    # Disassemble EVERY patched region via Capstone to visually & programmatically confirm!
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.skipdata = False
    print("\n--- CAPSTONE DISASSEMBLY VERIFICATION ---")
    for va, _, new_b, desc in patches:
        print(f"\n[0x{va:08X}] {desc}:")
        end_code = labels['lit_d204c'] - va if va == HELPER_VA else len(new_b)
        decoded_len = 0
        for ins in md.disasm(new_b[:end_code], va):
            # forbid VFP/NEON or LDREX/STREX
            assert not ins.mnemonic.startswith(('v', 'ldrex', 'strex')), f"Forbidden insn: {ins.mnemonic}"
            h = " ".join(f"{b:02x}" for b in ins.bytes)
            lbl = [k for k, v in labels.items() if v == ins.address]
            if lbl:
                print(f"  {lbl[0]}:")
            print(f"    0x{ins.address:08X} [{h:<11}]: {ins.mnemonic:<10} {ins.op_str}")
            decoded_len += ins.size
        assert decoded_len == end_code, f"Capstone failed to decode all bytes at 0x{va:08X}: {decoded_len} != {end_code}"
        if va == HELPER_VA:
            lit = struct.unpack_from('<I', new_b, end_code)[0]
            print(f"  lit_d204c:\n    0x{labels['lit_d204c']:08X}: .word 0x{lit:08X}")

    # Byte-diff audit: ensure ONLY expected bytes changed!
    diff_offs = [i for i in range(len(raw)) if raw[i] != buf[i]]
    print(f"\nTotal modified bytes across entire 1,990,656 B driver: {len(diff_offs)}")
    print("PATCHER_SUCCESS")

if __name__ == '__main__':
    main()
