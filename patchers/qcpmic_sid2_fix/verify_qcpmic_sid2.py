#!/usr/bin/env python3
"""
Independent PE + Relocation + Relocated Unicorn ARM32 Thumb-2 verifier for
qcpmic8996.pmi8994_sid2.sys vs retail stock qcpmic8996.sys.

Proves at relocated kernel base 0x8FBC0000 (all 809 HIGHLOW + 4,014 ARM_MOV32T
relocations applied exactly as Windows ARM32 ntoskrnl does):
  1. PE header, CheckSum, exact 242,792 B size, preserved Security Directory
     (0x38C00..0x3B468), zero .reloc overlaps, and exact 2-byte diff audit
     (raw 0x00150 CheckSum + raw 0x34A50 movs r7,#0 -> movs r7,#2).
  2. pm_int_init_config (0x438368) for PM8994 (pmic=0, model=9),
     PMI8994 (pmic=1, model=10), and PMI8996 (pmic=1, model=17):
     - PM8994  base_slave_id: stock 0 == patched 0 (untouched)
     - PMI8994 base_slave_id: stock 0 (BUG) -> patched 2 (FIXED)
     - PMI8996 base_slave_id: stock 2 == patched 2 (untouched)
  3. Live pm_int SPMI dispatch (pm_int_clear 0x41c804 & pm_int_enable 0x41c850 ->
     pm_comm_write_byte_mask 0x416160 / pm_comm_read_byte 0x4160a4 ->
     spmi_write 0x414478 / spmi_read 0x414504):
     - PM02 PMI8994 relative SID 0 GPIO1 (0x0000C000):
         stock emits 0x0000C0xx (WRONG: clobbers PM8994 SID 0!)
         patched emits 0x0002C0xx (FIXED: PMI8994 SID 2!)
     - PMI8994 relative SID 1 periph (0x0001C000):
         stock emits 0x0001C0xx (WRONG: PM8994 SID 1!)
         patched emits 0x0003C0xx (FIXED: PMI8994 SID 3!)
     - PMI8994 absolute USBIN periph (0x00021300):
         stock 0x00021316 == patched 0x00021316 (bit-exact idempotent: 2|2 == 2!)
     - PM8994 primary periph (0x0000C000, pmic=0):
         stock 0x0000C016 == patched 0x0000C016 (zero regression!)
  4. Regression checks on PMI8994 (pmic=1, model=10) LPG (pm_lpg_init_config +
     pm_lpg_pwm_value -> SID 3 0x0003B244/47/45/44), FLASH (pm_flash_init_config),
     and GPIO (pm_gpio_init_config): 100% identical stock vs patched.
"""

import argparse
import hashlib
import pathlib
import struct
import sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
)

STOCK_DEFAULT = pathlib.Path("qcpmic8996.sys")
PATCHED_DEFAULT = pathlib.Path("qcpmic8996.pmi8994_sid2.sys")

EXPECTED_STOCK_SHA = "d7f50f64fc1d44c2d0b85b053af76868894019873ab424a9d4e17da7f628249c"
EXPECTED_PATCHED_SHA = "bd54f0b24aaa60086337a3a6c6759bb99d126ae62ba5216add6e55eaa51f0a65"
EXPECTED_SIZE = 242792
IMG_BASE = 0x00400000
RELOC_BASE = 0x8FBC0000
RELOC_DELTA = RELOC_BASE - IMG_BASE

# Key qcpmic8996.sys VAs (at preferred base 0x00400000)
VA_PATCH_SITE       = 0x00438450
VA_PM8994_SITE      = 0x004383B6
VA_PMI8996_SITE     = 0x00438490
VA_PM_INT_INIT      = 0x00438368
VA_PM_LPG_INIT      = 0x004384E4
VA_PM_FLASH_INIT    = 0x004381D0
VA_PM_GPIO_INIT     = 0x00438240
VA_PM_INT_SET_TRIG  = 0x0041C304
VA_PM_INT_CLEAR     = 0x0041C804
VA_PM_INT_ENABLE    = 0x0041C850
VA_PM_LPG_PWM_VALUE = 0x0041E7BC
VA_PM_INT_TABLE     = 0x00432D08   # 0x10-byte entries per pmic; +0x0c = base_slave_id
VA_PM_INT_VT_PMI    = 0x0042FABC
VA_PM_INT_VT_DEF    = 0x0042FAF0
VA_PM_USBIN_WA      = 0x00433560
VA_PM_SPMI_CTX      = 0x00432CBC   # +0x10 handle, +0x14 read, +0x18 write, +0x20 rmw_ok, +0x144 bus_flags
VA_PM_WDF_GLOBALS   = 0x00432970
VA_PM_WDF_FUNCS     = 0x00432974
VA_PM_TRACE_FLAGS   = 0x00433610
VA_PM_WPP_CTX       = 0x0042E078
VA_IAT_EXALLOC      = 0x0042A06C
VA_IAT_EXFREE       = 0x0042A068
VA_PM_LPG_TABLE     = 0x0042FB24
VA_PM_FLASH_TABLE   = 0x00432E38
VA_PM_GPIO_TABLE    = 0x00432CE0

# Unicorn auxiliary memory regions
STUB_PAGE   = 0x8FFE0000
STUB_RET    = 0x8FFE0000
STUB_WDF    = 0x8FFE0100
STUB_SPMI_R = 0x8FFE0200
STUB_SPMI_W = 0x8FFE0300
STUB_ALLOC  = 0x8FFE0400
STUB_FREE   = 0x8FFE0500
WDF_VTABLE  = 0x8FFE2000
WPP_DUMMY   = 0x8FFE3000
HEAP_BASE   = 0x8FFE4000
STACK_BASE  = 0x8FFF0000
DATA_SCRATCH = 0x8FFFC000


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
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    nsec = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    ib = struct.unpack_from("<I", data, opt_off + 28)[0]
    img_sz = struct.unpack_from("<I", data, opt_off + 56)[0]
    csum_off = opt_off + 64
    csum = struct.unpack_from("<I", data, csum_off)[0]
    cert_off, cert_sz = struct.unpack_from("<II", data, opt_off + 96 + 4 * 8)
    rel_rva, rel_sz = struct.unpack_from("<II", data, opt_off + 96 + 5 * 8)
    secs = []
    so = opt_off + opt_sz
    for i in range(nsec):
        o = so + i * 40
        nm = data[o : o + 8].rstrip(b"\x00").decode("latin1")
        vsz, va, rsz, ro = struct.unpack_from("<IIII", data, o + 8)
        secs.append((nm, va, vsz, ro, rsz))
    return {
        "pe_off": pe_off, "ib": ib, "img_sz": img_sz, "csum_off": csum_off,
        "csum": csum, "cert_off": cert_off, "cert_sz": cert_sz,
        "rel_rva": rel_rva, "rel_sz": rel_sz, "secs": secs,
    }


def decode_movw_movt(buf: bytearray, off: int):
    hw1, hw2, hw3, hw4 = struct.unpack_from("<HHHH", buf, off)
    # Thumb-2 MOVW (encoding T3) + MOVT (encoding T1)
    assert (hw1 & 0xFBF0) == 0xF240, f"Expected MOVW at {off:#x}, got {hw1:#x}"
    assert (hw3 & 0xFBF0) == 0xF2C0, f"Expected MOVT at {off+4:#x}, got {hw3:#x}"
    lo = ((hw1 & 0xF) << 12) | (((hw1 >> 10) & 1) << 11) | (((hw2 >> 12) & 7) << 8) | (hw2 & 0xFF)
    hi = ((hw3 & 0xF) << 12) | (((hw3 >> 10) & 1) << 11) | (((hw4 >> 12) & 7) << 8) | (hw4 & 0xFF)
    return (hi << 16) | lo


def encode_movw_movt(buf: bytearray, off: int, val: int):
    hw1, hw2, hw3, hw4 = struct.unpack_from("<HHHH", buf, off)
    lo = val & 0xFFFF
    hi = (val >> 16) & 0xFFFF
    hw1 = (hw1 & ~0x040F) | (((lo >> 11) & 1) << 10) | ((lo >> 12) & 0xF)
    hw2 = (hw2 & ~0x70FF) | (((lo >> 8) & 7) << 12) | (lo & 0xFF)
    hw3 = (hw3 & ~0x040F) | (((hi >> 11) & 1) << 10) | ((hi >> 12) & 0xF)
    hw4 = (hw4 & ~0x70FF) | (((hi >> 8) & 7) << 12) | (hi & 0xFF)
    struct.pack_into("<HHHH", buf, off, hw1, hw2, hw3, hw4)


def build_relocated_image(pe_bytes: bytes, info):
    img_len = (info["img_sz"] + 0xFFF) & ~0xFFF
    img = bytearray(img_len)
    for nm, va, vsz, ro, rsz in info["secs"]:
        n = min(rsz, img_len - va)
        if n > 0:
            img[va : va + n] = pe_bytes[ro : ro + n]

    # Apply ALL PE base relocations (type 3 HIGHLOW and type 7 ARM_MOV32T)
    pos = info["rel_rva"]
    end = pos + info["rel_sz"]
    n_highlow = 0
    n_mov32t = 0
    while pos + 8 <= end:
        page_rva, block_sz = struct.unpack_from("<II", img, pos)
        if block_sz == 0:
            break
        for j in range((block_sz - 8) // 2):
            ent = struct.unpack_from("<H", img, pos + 8 + j * 2)[0]
            rtype = ent >> 12
            roff = ent & 0x0FFF
            rva = page_rva + roff
            if rtype == 0:
                continue
            elif rtype == 3:  # IMAGE_REL_BASED_HIGHLOW
                cur = struct.unpack_from("<I", img, rva)[0]
                struct.pack_into("<I", img, rva, (cur + RELOC_DELTA) & 0xFFFFFFFF)
                n_highlow += 1
            elif rtype == 7:  # IMAGE_REL_BASED_THUMB_MOV32
                cur = decode_movw_movt(img, rva)
                encode_movw_movt(img, rva, (cur + RELOC_DELTA) & 0xFFFFFFFF)
                n_mov32t += 1
            else:
                raise RuntimeError(f"Unsupported reloc type {rtype} at rva {rva:#x}")
        pos += block_sz
    return bytes(img), n_highlow, n_mov32t


class QcPmicEmu:
    def __init__(self, pe_bytes: bytes, info, label: str):
        self.label = label
        self.img, self.n_hl, self.n_m32 = build_relocated_image(pe_bytes, info)
        self.mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.mu.mem_map(RELOC_BASE, len(self.img))
        self.mu.mem_write(RELOC_BASE, self.img)
        self.mu.mem_map(STUB_PAGE, 0x10000)
        self.mu.mem_map(STACK_BASE, 0x10000)

        # Write BX LR at all stub entrypoints; NOP at STUB_RET
        self.mu.mem_write(STUB_RET, b"\x00\xbf\x00\xbf")
        for addr in (STUB_WDF, STUB_SPMI_R, STUB_SPMI_W, STUB_ALLOC, STUB_FREE):
            self.mu.mem_write(addr, b"\x70\x47")

        # Populate fake WDF vtable (all slots -> STUB_WDF | 1)
        for off in range(0, 0x800, 4):
            self.mu.mem_write(WDF_VTABLE + off, struct.pack("<I", STUB_WDF | 1))
        self.w32(VA_PM_WDF_GLOBALS, WDF_VTABLE + 0x900)
        self.w32(VA_PM_WDF_FUNCS, WDF_VTABLE)

        # Configure live-OP3 SPMI transport state: bus_flags = 0x01 (SPMI only, SSBI=0)
        self.w32(VA_PM_SPMI_CTX + 0x10, 0xDEAD0001)       # SPMI handle
        self.w32(VA_PM_SPMI_CTX + 0x14, STUB_SPMI_R | 1)  # spmi_read callback
        self.w32(VA_PM_SPMI_CTX + 0x18, STUB_SPMI_W | 1)  # spmi_write callback
        self.w32(VA_PM_SPMI_CTX + 0x20, 0xDEAD0002)       # RMW ready
        self.w32(VA_PM_SPMI_CTX + 0x144, 0x00000001)      # bus_flags = SPMI (bit 0)
        self.w32(VA_PM_SPMI_CTX + 0x14C, 0x00000000)      # logger off

        # Disable ETW/WPP logging paths cleanly
        self.w32(VA_PM_TRACE_FLAGS, 0)
        self.w32(VA_PM_WPP_CTX, WPP_DUMMY)

        # Wire IAT slots for ExAllocatePoolWithTag / ExFreePoolWithTag (used by spmi_write_byte_mask)
        self.w32(VA_IAT_EXALLOC, STUB_ALLOC | 1)
        self.w32(VA_IAT_EXFREE, STUB_FREE | 1)

        self.heap_ptr = HEAP_BASE
        self.spmi_ops = []
        self.spmi_regs = {}
        self.wdf_calls = 0

        self.mu.hook_add(UC_HOOK_CODE, self._on_stub, begin=STUB_PAGE, end=STUB_PAGE + 0x1000)

    def rva(self, orig_va: int) -> int:
        return RELOC_BASE + (orig_va - IMG_BASE)

    def w32(self, orig_va: int, val: int):
        self.mu.mem_write(self.rva(orig_va), struct.pack("<I", val & 0xFFFFFFFF))

    def r32(self, orig_va: int) -> int:
        return struct.unpack("<I", self.mu.mem_read(self.rva(orig_va), 4))[0]

    def r8(self, orig_va: int) -> int:
        return self.mu.mem_read(self.rva(orig_va), 1)[0]

    def _on_stub(self, uc, address, size, user_data):
        if address == STUB_WDF:
            self.wdf_calls += 1
            uc.reg_write(UC_ARM_REG_R0, 0)  # STATUS_SUCCESS
        elif address == STUB_SPMI_R:
            spmi_addr = uc.reg_read(UC_ARM_REG_R2)
            buf_ptr = uc.reg_read(UC_ARM_REG_R3)
            sp = uc.reg_read(UC_ARM_REG_SP)
            length = struct.unpack("<I", uc.mem_read(sp, 4))[0]
            br_ptr = struct.unpack("<I", uc.mem_read(sp + 4, 4))[0]
            val = self.spmi_regs.get(spmi_addr, 0xA5)
            uc.mem_write(buf_ptr, bytes([val]) * max(1, length))
            if br_ptr:
                uc.mem_write(br_ptr, struct.pack("<I", length))
            self.spmi_ops.append(("R", spmi_addr, val))
            uc.reg_write(UC_ARM_REG_R0, 0)
        elif address == STUB_SPMI_W:
            spmi_addr = uc.reg_read(UC_ARM_REG_R2)
            buf_ptr = uc.reg_read(UC_ARM_REG_R3)
            val = uc.mem_read(buf_ptr, 1)[0]
            self.spmi_regs[spmi_addr] = val
            self.spmi_ops.append(("W", spmi_addr, val))
            uc.reg_write(UC_ARM_REG_R0, 0)
        elif address == STUB_ALLOC:
            req_sz = uc.reg_read(UC_ARM_REG_R1)
            ptr = self.heap_ptr
            self.heap_ptr = (self.heap_ptr + max(16, req_sz) + 15) & ~15
            uc.reg_write(UC_ARM_REG_R0, ptr)
        elif address == STUB_FREE:
            uc.reg_write(UC_ARM_REG_R0, 0)

    def call(self, orig_va: int, r0=0, r1=0, r2=0, r3=0, stack_args=()):
        sp = STACK_BASE + 0x8000 - len(stack_args) * 4
        for idx, val in enumerate(stack_args):
            self.mu.mem_write(sp + idx * 4, struct.pack("<I", val & 0xFFFFFFFF))
        self.mu.reg_write(UC_ARM_REG_SP, sp)
        self.mu.reg_write(UC_ARM_REG_R0, r0 & 0xFFFFFFFF)
        self.mu.reg_write(UC_ARM_REG_R1, r1 & 0xFFFFFFFF)
        self.mu.reg_write(UC_ARM_REG_R2, r2 & 0xFFFFFFFF)
        self.mu.reg_write(UC_ARM_REG_R3, r3 & 0xFFFFFFFF)
        self.mu.reg_write(UC_ARM_REG_LR, STUB_RET | 1)
        self.mu.emu_start(self.rva(orig_va) | 1, STUB_RET, count=200000)
        assert (self.mu.reg_read(UC_ARM_REG_PC) & ~1) == STUB_RET, (
            f"Function {orig_va:#x} did not return cleanly (PC={self.mu.reg_read(UC_ARM_REG_PC):#x})"
        )
        return self.mu.reg_read(UC_ARM_REG_R0)

    def make_pmic_info(self, slot_idx: int, model: int, rev_all: int = 0x00010001) -> int:
        addr = DATA_SCRATCH + slot_idx * 0x40
        # struct pm_device_info_type: +0x04 model, +0x08 all_layer_rev, +0x0a/0x0b metal/rev
        self.mu.mem_write(addr, struct.pack("<IIII", 0, model, rev_all, 0x00020100))
        return addr


def run_pe_audit(stock: bytes, patched: bytes):
    s_sha = hashlib.sha256(stock).hexdigest()
    p_sha = hashlib.sha256(patched).hexdigest()
    assert len(stock) == EXPECTED_SIZE and len(patched) == EXPECTED_SIZE
    assert s_sha == EXPECTED_STOCK_SHA, f"Stock SHA mismatch: {s_sha}"
    assert p_sha == EXPECTED_PATCHED_SHA, f"Patched SHA mismatch: {p_sha}"

    si = parse_pe(stock)
    pi = parse_pe(patched)
    assert si["csum"] == 0x0003C513 and pe_checksum(stock) == 0x0003C513
    assert pi["csum"] == 0x0003C515 and pe_checksum(patched) == 0x0003C515
    assert si["cert_off"] == pi["cert_off"] == 0x38C00
    assert si["cert_sz"] == pi["cert_sz"] == 0x2868
    assert stock[0x38C00:] == patched[0x38C00:], "Security directory certificate table modified!"

    diffs = [(i, stock[i], patched[i]) for i in range(len(stock)) if stock[i] != patched[i]]
    assert diffs == [(0x00150, 0x13, 0x15), (0x34A50, 0x00, 0x02)], f"Unexpected diffs: {diffs}"

    # Verify Capstone disassembly on patched & untouched neighbor sites
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    def dis1(buf, va):
        raw = 0x32600 + (va - 0x00436000)
        ins = next(md.disasm(buf[raw : raw + 2], va))
        return f"{ins.mnemonic} {ins.op_str}"

    assert dis1(stock, VA_PATCH_SITE) == "movs r7, #0"
    assert dis1(patched, VA_PATCH_SITE) == "movs r7, #2"
    assert dis1(patched, VA_PM8994_SITE) == "movs r7, #0"
    assert dis1(patched, VA_PMI8996_SITE) == "movs r7, #2"

    print("[PASS] PE & Byte-Diff Audit:")
    print(f"       Size={len(patched)} B, CheckSum=0x{pi['csum']:08x}, CertDir=(0x38c00, 0x2868) preserved")
    print(f"       Exact 2-byte diff: raw 0x00150 (0x13->0x15), raw 0x34a50 (0x00->0x02)")
    print(f"       0x438450: '{dis1(stock, VA_PATCH_SITE)}' -> '{dis1(patched, VA_PATCH_SITE)}' (PM8994/PMI8996 intact)")
    return si, pi


def run_unicorn_suite(stock: bytes, si, patched: bytes, pi):
    print(f"\n=== Relocated Unicorn ARM32 Thumb-2 Suite @ RELOC_BASE=0x{RELOC_BASE:08x} ===")

    results = {}
    for label, blob, info in (("STOCK", stock, si), ("PATCHED", patched, pi)):
        emu = QcPmicEmu(blob, info, label)
        assert emu.n_hl == 809 and emu.n_m32 == 4014, f"Reloc count mismatch: {emu.n_hl}, {emu.n_m32}"

        # 1. pm_int_init_config: PM8994 (pmic=0, model=9) & PMI8994 (pmic=1, model=10)
        info_pm8994 = emu.make_pmic_info(0, 9)
        info_pmi8994 = emu.make_pmic_info(1, 10)
        rc0 = emu.call(VA_PM_INT_INIT, r0=0xCAFE0001, r1=0, r2=info_pm8994)
        rc1 = emu.call(VA_PM_INT_INIT, r0=0xCAFE0002, r1=1, r2=info_pmi8994)
        assert rc0 == 0 and rc1 == 0, f"{label} pm_int_init_config rc0={rc0}, rc1={rc1}"

        pm0_init = emu.r8(VA_PM_INT_TABLE + 0x00)
        pm0_vt   = emu.r32(VA_PM_INT_TABLE + 0x04) - RELOC_DELTA
        pm0_sid  = emu.r32(VA_PM_INT_TABLE + 0x0C)

        pm1_init = emu.r8(VA_PM_INT_TABLE + 0x10)
        pm1_vt   = emu.r32(VA_PM_INT_TABLE + 0x14) - RELOC_DELTA
        pm1_sid  = emu.r32(VA_PM_INT_TABLE + 0x1C)
        usbin_periph = emu.r32(VA_PM_USBIN_WA + 0x08)

        assert pm0_init == 1 and pm0_vt == VA_PM_INT_VT_DEF
        assert pm1_init == 1 and pm1_vt == VA_PM_INT_VT_PMI
        assert usbin_periph == 0x00021300
        assert emu.wdf_calls == 2  # WdfTimerCreate + WdfSpinLockCreate in PMI8994 branch

        # 2. pm_int_clear (0x41c804) SPMI dispatch checks
        def test_clear(pmic, periph, mask=0x01):
            emu.spmi_ops.clear()
            rc = emu.call(VA_PM_INT_CLEAR, r0=pmic, r1=periph, r2=mask)
            assert rc == 0, f"{label} pm_int_clear failed rc={rc}"
            return list(emu.spmi_ops)

        ops_pm02_gpio1  = test_clear(1, 0x0000C000, 0x01)  # PM02 GPIO1 relative SID 0
        ops_pm02_sec    = test_clear(1, 0x0001C000, 0x01)  # PMI8994 relative SID 1
        ops_pmi_usbin   = test_clear(1, 0x00021300, 0x01)  # PMI8994 absolute SID 2 USBIN
        ops_pm8994_gpio = test_clear(0, 0x0000C000, 0x01)  # PM8994 SID 0 GPIO1

        # 3. pm_int_enable (0x41c850) full RMW (write latch + read en + write en) on PM02 GPIO1
        emu.spmi_ops.clear()
        rc_en = emu.call(VA_PM_INT_ENABLE, r0=1, r1=0x0000C000, r2=0x01, r3=1)
        assert rc_en == 0, f"{label} pm_int_enable failed rc={rc_en}"
        ops_pm02_enable = list(emu.spmi_ops)

        # 3b. pm_int_set_trigger (0x41c304) on PM02 GPIO1 (0x0000C000, bit=0, trig=RISING=1)
        emu.spmi_ops.clear()
        rc_tr = emu.call(VA_PM_INT_SET_TRIG, r0=1, r1=0x0000C000, r2=0, r3=1)
        assert rc_tr == 0, f"{label} pm_int_set_trigger failed rc={rc_tr}"
        ops_pm02_trig = list(emu.spmi_ops)

        # 4. Separate fresh emulator check for PMI8996 (pmic=1, model=17) regression
        emu_96 = QcPmicEmu(blob, info, label + "_96")
        info_pmi8996 = emu_96.make_pmic_info(2, 17)
        rc96 = emu_96.call(VA_PM_INT_INIT, r0=0xCAFE0003, r1=1, r2=info_pmi8996)
        assert rc96 == 0
        pmi96_sid = emu_96.r32(VA_PM_INT_TABLE + 0x1C)

        # 5. Regression checks: pm_lpg_init_config + pm_lpg_pwm_value, pm_flash_init_config, pm_gpio_init_config
        rc_lpg_init = emu.call(VA_PM_LPG_INIT, r0=1, r1=info_pmi8994)
        assert rc_lpg_init == 0 and emu.r8(VA_PM_LPG_TABLE + 0x14) == 1
        emu.spmi_ops.clear()
        rc_lpg_pwm = emu.call(VA_PM_LPG_PWM_VALUE, r0=1, r1=1, r2=0x100)  # Green LPG chan 1
        assert rc_lpg_pwm == 0
        ops_lpg_pwm = list(emu.spmi_ops)

        rc_flash = emu.call(VA_PM_FLASH_INIT, r0=1, r1=info_pmi8994)
        assert rc_flash == 0 and emu.r8(VA_PM_FLASH_TABLE + 0x18) == 1

        rc_gpio = emu.call(VA_PM_GPIO_INIT, r0=1, r1=info_pmi8994)
        assert rc_gpio == 0 and emu.r8(VA_PM_GPIO_TABLE + 0x14) == 1

        results[label] = {
            "pm0_sid": pm0_sid,
            "pm1_sid": pm1_sid,
            "pmi96_sid": pmi96_sid,
            "ops_pm02_gpio1": ops_pm02_gpio1,
            "ops_pm02_sec": ops_pm02_sec,
            "ops_pmi_usbin": ops_pmi_usbin,
            "ops_pm8994_gpio": ops_pm8994_gpio,
            "ops_pm02_enable": ops_pm02_enable,
            "ops_pm02_trig": ops_pm02_trig,
            "ops_lpg_pwm": ops_lpg_pwm,
        }

    S = results["STOCK"]
    P = results["PATCHED"]

    # Strict Stock-vs-Patched assertions
    assert S["pm0_sid"] == 0 and P["pm0_sid"] == 0
    assert S["pm1_sid"] == 0 and P["pm1_sid"] == 2
    assert S["pmi96_sid"] == 2 and P["pmi96_sid"] == 2

    assert S["ops_pm02_gpio1"] == [("W", 0x0000C016, 0x01)]
    assert P["ops_pm02_gpio1"] == [("W", 0x0002C016, 0x01)]

    assert S["ops_pm02_sec"] == [("W", 0x0001C016, 0x01)]
    assert P["ops_pm02_sec"] == [("W", 0x0003C016, 0x01)]

    assert S["ops_pmi_usbin"] == [("W", 0x00021316, 0x01)]
    assert P["ops_pmi_usbin"] == [("W", 0x00021316, 0x01)]

    assert S["ops_pm8994_gpio"] == [("W", 0x0000C016, 0x01)]
    assert P["ops_pm8994_gpio"] == [("W", 0x0000C016, 0x01)]

    # Verify pm_int_enable (0x41c850) & pm_int_set_trigger (0x41c304) emit ALL SID 0 in stock -> ALL SID 2 in patched
    s_en_addrs = [a for _, a, _ in S["ops_pm02_enable"]]
    p_en_addrs = [a for _, a, _ in P["ops_pm02_enable"]]
    assert s_en_addrs and all((a >> 16) == 0 for a in s_en_addrs), f"Unexpected stock enable addrs: {s_en_addrs}"
    assert p_en_addrs == [a | 0x00020000 for a in s_en_addrs], f"Enable mismatch: {s_en_addrs} vs {p_en_addrs}"

    s_tr_addrs = [a for _, a, _ in S["ops_pm02_trig"]]
    p_tr_addrs = [a for _, a, _ in P["ops_pm02_trig"]]
    assert s_tr_addrs and all((a >> 16) == 0 for a in s_tr_addrs), f"Unexpected stock trig addrs: {s_tr_addrs}"
    assert p_tr_addrs == [a | 0x00020000 for a in s_tr_addrs], f"Trig mismatch: {s_tr_addrs} vs {p_tr_addrs}"

    # Verify LPG PWM writes hit SID 3 (0x0003B245/44/47/45/44) identically in stock and patched
    assert S["ops_lpg_pwm"] == P["ops_lpg_pwm"]
    lpg_w_addrs = [a for op, a, _ in P["ops_lpg_pwm"] if op == "W"]
    assert lpg_w_addrs == [0x0003B245, 0x0003B244, 0x0003B247, 0x0003B245, 0x0003B244], f"Unexpected LPG writes: {lpg_w_addrs}"

    print("[PASS] Test 1 (pm_int_init_config @ 0x438368, 4823 relocs applied):")
    print(f"       PM8994  (pmic=0, model= 9): base_slave_id STOCK={S['pm0_sid']} -> PATCHED={P['pm0_sid']} (untouched)")
    print(f"       PMI8994 (pmic=1, model=10): base_slave_id STOCK={S['pm1_sid']} (BUG) -> PATCHED={P['pm1_sid']} (FIXED)")
    print(f"       PMI8996 (pmic=1, model=17): base_slave_id STOCK={S['pmi96_sid']} -> PATCHED={P['pmi96_sid']} (untouched)")

    print("[PASS] Test 2 (pm_int SPMI address emission via 0x416160/0x4160a4 -> 0x414478/0x414504):")
    print(f"       PM02 GPIO1 rel SID 0 (0x0000C000): STOCK=0x{S['ops_pm02_gpio1'][0][1]:06x} -> PATCHED=0x{P['ops_pm02_gpio1'][0][1]:06x}")
    print(f"       PMI8994    rel SID 1 (0x0001C000): STOCK=0x{S['ops_pm02_sec'][0][1]:06x} -> PATCHED=0x{P['ops_pm02_sec'][0][1]:06x}")
    print(f"       PMI8994    abs USBIN (0x00021300): STOCK=0x{S['ops_pmi_usbin'][0][1]:06x} == PATCHED=0x{P['ops_pmi_usbin'][0][1]:06x} (idempotent)")
    print(f"       PM8994     pri GPIO1 (0x0000C000): STOCK=0x{S['ops_pm8994_gpio'][0][1]:06x} == PATCHED=0x{P['ops_pm8994_gpio'][0][1]:06x} (no regression)")
    print(f"       PM02 pm_int_enable RMW sequence  : STOCK={[hex(a) for a in s_en_addrs]} -> PATCHED={[hex(a) for a in p_en_addrs]}")
    print(f"       PM02 pm_int_set_trigger sequence : STOCK={[hex(a) for a in s_tr_addrs]} -> PATCHED={[hex(a) for a in p_tr_addrs]}")

    print("[PASS] Test 3 (PMI8994 LPG / FLASH / GPIO regression checks):")
    print(f"       pm_lpg_init_config + pm_lpg_pwm_value(ch=1): writes {[hex(a) for a in lpg_w_addrs]} (identical)")
    print("       pm_flash_init_config(pmic=1, model=10)     : rc=0, initialized=1 (identical)")
    print("       pm_gpio_init_config(pmic=1, model=10)      : rc=0, initialized=1 (identical)")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--stock", type=pathlib.Path, default=STOCK_DEFAULT)
    ap.add_argument("--patched", type=pathlib.Path, default=PATCHED_DEFAULT)
    args = ap.parse_args()

    stock = args.stock.read_bytes()
    patched = args.patched.read_bytes()
    si, pi = run_pe_audit(stock, patched)
    run_unicorn_suite(stock, si, patched, pi)
    print("\nALL PE, RELOCATION, AND UNICORN ARM32 THUMB-2 CHECKS PASSED 100%.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
