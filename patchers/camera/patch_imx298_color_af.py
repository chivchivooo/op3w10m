#!/usr/bin/env python3
"""
Rear camera (Sony IMX298), step 2: correct colors and autofocus.

Input is the output of patch_ov16860_to_imx298.py. That driver still has HP's
color tables for another sensor and HP's focus code for another focus chip.

Color:
  - black level, linearization, lens shading, white balance references and
    color matrices come from the OnePlus 3 chromatix libraries. HP's black
    level left a violet haze over dark areas.
  - SensorDriver_EnableFrontCam_LSC() returns at once. It is meant for HP's
    front camera, which has the same I2C address (0x34), and it wrote a wrong
    shading table into the IMX298: green and magenta blotches.
Focus:
  - the ROHM BU63165GWL focus and OIS chip gets its firmware at start, and
    focus positions are sent the way the OnePlus 3 kernel sends them.
  - needs GPIO 39 from boot/grand_master_v3 (patch 15), which powers the chip.

Needs: pip install keystone-engine capstone
"""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from pe_image import PEImage, read_checked, write_checked  # noqa: E402

from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs  # noqa: E402
from keystone import KS_ARCH_ARM, KS_MODE_THUMB, Ks  # noqa: E402

IN_SHA = "fb5ba876b34ec2254104453ac2355d830d955b85f84954e6ebf0577987f90e54"
OUT_SHA = "cc989b22fed47eb249dcd35404d99a280d820b802fedace1a2dcbeb09223cca2"
COMMON_SHA = "62823ccab1a6a0bc7136a7c90d81d8c0e890838d477ae37690fcff54af14555d"
PREVIEW_SHA = "b964febfba1968d12bf397f4a12dfc0ac47cbf57726f12c76341fe4d77786f72"
OIS_SHA = "7afafc91554b3ffeb676740eabbcae00b79d7ea4f3cc29fdeb4760d84f5dc52f"

# Unused, relocation-free space in the driver
CHUNK0_VA, CHUNK0_SZ = 0x00439558, 2880  # actuator init_settings[]
CHUNK1_VA, CHUNK1_SZ = 0x00437818, 792   # tail of the IMX298 register buffer
VA_OIS_SCRIPT = 0x00436070               # old OV16860 resolution table
VA_FMT_OIS = 0x004362E0
VA_FMT_AF = 0x00436340
VA_AF_LOGCNT = 0x00436390

VA_INITREGS = 0x0040ADD4   # Actuator_InitRegs
VA_OIS_INIT = 0x0040B2CC   # replaced by BU63165_OIS_Init
VA_WRITEFOC1 = 0x0040B164  # Actuator_WriteFocus, replaced
VA_WRITEFOC2 = 0x0040BA08  # second copy, jumps to the first
VA_FRONT_LSC = 0x0040988C  # SensorDriver_EnableFrontCam_LSC
VA_ACTUATOR = 0x00439438   # actuator_driver_t

ks = Ks(KS_ARCH_ARM, KS_MODE_THUMB)
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)


def elf_data(raw):
    """Return the .data section of a 32-bit ELF file."""
    table = struct.unpack_from("<I", raw, 32)[0]
    size, count, names = struct.unpack_from("<HHH", raw, 46)
    strings = struct.unpack_from("<I", raw, table + names * size + 16)[0]
    for i in range(count):
        name, _, _, _, off, length = struct.unpack_from("<6I", raw, table + i * size)
        if raw[strings + name:raw.index(b"\0", strings + name)] == b".data":
            return raw[off:off + length]
    raise SystemExit("no .data section")


def patch_color(pe, common, preview):
    common = elf_data(common)[0x24:]
    preview = elf_data(preview)
    # List of 36 chromatix tables: pointer and name
    tables = [struct.unpack_from("<I", pe.original, 0xD5278 + i * 0x40)[0] for i in range(36)]
    assert tables[0] == 0x0057C100 and len(common) == 0xD050

    # Black level, linearization, BLSS off, lens shading triggers
    pe.patch(tables[0] + 0x14, common[0x14:0x9B8])
    # Lens shading: TL84, TL84 in low light, LED, strobe. OnePlus tables 8..11
    # hold raw values that this camera core cannot use, so they are not copied.
    mesh = 0xDD4
    for dst, src in ((0, 0), (4, 0), (12, 12), (13, 13)):
        pe.patch(tables[0] + 0x9B8 + dst * mesh, common[0x9B8 + src * mesh:0x9B8 + (src + 1) * mesh])
    # White balance reference points in the 16 3A tables
    for va in tables[19:35]:
        pe.patch(va + 0x0C, preview[0x38:0xB8])
    # Seven color matrices in the 9 ISP tables
    d65, tl84, a = (preview[o:o + 36] for o in (0x13F8, 0x1458, 0x14B8))
    for va in tables[1:10]:
        for slot, matrix in enumerate((tl84, tl84, d65, d65, a, a, d65)):
            pe.patch(va + 0x34A4 + slot * 44, matrix)

    # movs r0, #1 ; bx lr
    pe.patch(VA_FRONT_LSC, bytes.fromhex("01207047"), expected=bytes.fromhex("2de9f84f"))


def assemble_with_pool(base_va, asm_lines, pool_u32s, max_bytes):
    replaced = []
    slot_indices = []
    for line in asm_lines:
        if "POOL(" in line:
            reg_part, pool_part = line.split("POOL(")
            idx = int(pool_part.split(")")[0])
            slot_indices.append(idx)
            replaced.append(f"{reg_part}[pc, #0x100]")
        else:
            replaced.append(line)
    src = "\n".join(replaced)
    enc, _ = ks.asm(src, base_va)
    code = bytearray(enc)
    while (base_va + len(code)) % 4 != 0:
        code += b"\x00\xbf"  # NOP
    pool_va = base_va + len(code)

    s_i = 0
    for ins in md.disasm(bytes(code), base_va):
        if ins.mnemonic == "ldr.w" and "[pc," in ins.op_str:
            p_idx = slot_indices[s_i]
            target_va = pool_va + p_idx * 4
            pc_aligned = (ins.address + 4) & ~3
            delta = target_va - pc_aligned
            assert 0 <= delta < 0x1000, f"bad pool delta {delta}"
            off = ins.address - base_va
            hw1, hw2 = struct.unpack_from("<HH", code, off)
            assert hw1 == 0xF8DF, f"unexpected hw1 0x{hw1:04x}"
            rt = (hw2 >> 12) & 0xF
            struct.pack_into("<HH", code, off, 0xF8DF, (rt << 12) | delta)
            s_i += 1
    assert s_i == len(slot_indices)

    for v in pool_u32s:
        code += struct.pack("<I", v)
    assert len(code) <= max_bytes, f"Function at 0x{base_va:08x} too big: {len(code)} > {max_bytes}"
    return bytes(code), pool_va


def read_ois_firmware(ois_raw):
    """Read the 120 start-up records of the focus chip from the OnePlus library."""
    assert struct.unpack_from("<I", ois_raw, 0x5060)[0] == 120
    pre, program, coeff, post = [], bytearray(), bytearray(), []
    for i in range(120):
        addr, _, data, dtype, _, _, ptr = struct.unpack_from("<7I", ois_raw, 0x5064 + i * 28)
        if dtype == 2:
            payload = struct.pack(">H", data)
        elif dtype == 1:
            payload = struct.pack("B", data & 0xFF)
        else:
            assert dtype == 9
            payload = bytes.fromhex(ois_raw[ptr:ois_raw.index(b"\0", ptr)].decode("ascii"))
        if i <= 7:
            pre.append((addr, payload))
        elif i <= 101:
            assert addr >> 8 == 0x80
            program += bytes([addr & 0xFF]) + payload
        elif i <= 116:
            assert addr >> 8 == 0x88
            coeff += bytes([addr & 0xFF]) + payload
        else:
            post.append((addr, payload))
    assert (len(program), len(coeff)) == (3079, 484)
    return pre, bytes(program), bytes(coeff), post


def patch_focus(pe, ois_raw):
    pre, program, coeff, post = read_ois_firmware(ois_raw)
    part0, part1 = program[:CHUNK0_SZ], program[CHUNK0_SZ:]
    assert len(part1) + len(coeff) <= CHUNK1_SZ

    # Start-up script. Register write: u16 address, u8 length, data.
    # Raw stream: u16 0xFFFE, u8 opcode, u8 0, u32 data address, u16 length.
    # End: u16 0xFFFF.
    script = bytearray()
    for addr, payload in pre:
        script += struct.pack("<HB", addr, len(payload)) + payload
    for opcode, va, length in ((0x80, CHUNK0_VA, len(part0)), (0x80, CHUNK1_VA, len(part1)),
                               (0x88, CHUNK1_VA + len(part1), len(coeff))):
        script += struct.pack("<HBBHHH", 0xFFFE, opcode, 0, va & 0xFFFF, va >> 16, length)
    for addr, payload in post:
        script += struct.pack("<HB", addr, len(payload)) + payload
    script += b"\xff\xff"
    assert len(script) <= VA_FMT_OIS - VA_OIS_SCRIPT

    pe.patch(0x00437B78, b"bu64297\0")                             # actuator name
    for off, fmt, value in (
            (0x040, "<I", 0x1C),    # I2C address
            (0x048, "<I", 1),       # 1-byte data
            (0x04C, "<I", 1),       # 1-byte register address
            (0x050, "<I", 0),       # voice coil motor
            (0x11C, "<I", 0),       # no init settings, BU63165_OIS_Init does it
            (0xC84, "<H", 248),     # position at infinity
            (0xC8C, "<H", 312),     # step, with qvalue: positions 248..759
            (0xC90, "<I", 256),     # qvalue
            (0xCCC, "<I", 0x90),
            (0xEAC, "<I", 0x90)):
        pe.patch(VA_ACTUATOR + off, struct.pack(fmt, value))
    pe.patch(CHUNK0_VA, part0)
    pe.patch(CHUNK1_VA, part1 + coeff)
    pe.patch(VA_OIS_SCRIPT, bytes(script))
    pe.patch(VA_FMT_OIS, b"[BU63165 OIS] v5 0x8200: 0x%04x -> 0x%04x (n=%d err=%d)\0")
    pe.patch(VA_FMT_AF, b"[BU63165 AF] v5 WriteFocus dac=%d (0x%x) ok=%d\0")
    pe.patch(VA_AF_LOGCNT, bytes(4))

    ois_pool = [
        VA_OIS_INIT,    # 0: anchor VA (slide_anchor == VA_OIS_INIT)
        0x0044CFBE,     # 1: g_i2c_addr
        0x0044CE23,     # 2: g_addr_type
        0x0044CFC2,     # 3: g_data_type
        0x0044CFC8,     # 4: g_cci_bus_handle (u32)
        VA_OIS_SCRIPT,  # 5: BU63165 v5 OIS script in CHUNK2
        0x0042F9C0,     # 6: ETW Always EVENT_DESCRIPTOR
        VA_FMT_OIS,     # 7: "[BU63165 OIS] v5 0x8200: 0x%04x -> 0x%04x (n=%d err=%d)"
    ]

    # Stack frame: push.w {r4..r11, lr} (36 B) + sub sp, #0x44 (68 B) = 104 B (8-byte aligned!)
    #   [sp + 0x00] = ETW arg5 (ok_cnt)
    #   [sp + 0x04] = ETW arg6 (err_cnt)
    #   [sp + 0x08] = u16 before_8200
    #   [sp + 0x0A] = u16 after_8200
    #   [sp + 0x0C] = saved g_i2c_addr (u8)
    #   [sp + 0x0D] = saved g_addr_type (u8)
    #   [sp + 0x0E] = saved g_data_type (u8)
    #   [sp + 0x10..0x11] = centering payload {0x0D, 0x0D}
    #   [sp + 0x14..0x43] = clean zero-init 48-byte cci_req (r5 = sp + 0x14)
    ois_asm = [
        "slide_anchor:",
        "push.w {r4, r5, r6, r7, r8, r9, r10, r11, lr}",
        "sub sp, #0x44",
        # Compute r9 = runtime_VA(slide_anchor) - VA_OIS_INIT = exact ASLR slide!
        "adr.w r9, slide_anchor",
        "ldr.w r3, POOL(0)",
        "sub.w r9, r9, r3",
        # Zero-init 48-byte stack cci_req at r5 = sp + 0x14
        "add r5, sp, #0x14",
        "movs r3, #0",
        "movs r2, #0",
        "zero_req_ois:",
        "str r3, [r5, r2]",
        "adds r2, r2, #4",
        "cmp r2, #0x30",
        "blo zero_req_ois",
        # Populate constant cci_req fields once
        "mov.w r3, #0x190",
        "str r3, [r5, #0x04]",
        "movs r3, #0x1c",
        "strb r3, [r5, #0x08]",
        "movs r3, #1",
        "strh r3, [r5, #0x20]",
        "ldr.w r3, POOL(4)",
        "add r3, r9",
        "ldr r3, [r3]",
        "str r3, [r5, #0x2c]",
        # Save g_i2c_addr, g_addr_type, g_data_type and set 0x1C, 2, 2 for 0x8200 reads
        "ldr.w r0, POOL(1)",
        "add r0, r9",
        "ldrb r3, [r0]",
        "strb.w r3, [sp, #0x0c]",
        "movs r3, #0x1c",
        "strb r3, [r0]",
        "ldr.w r0, POOL(2)",
        "add r0, r9",
        "ldrb r3, [r0]",
        "strb.w r3, [sp, #0x0d]",
        "movs r3, #2",
        "strb r3, [r0]",
        "ldr.w r0, POOL(3)",
        "add r0, r9",
        "ldrb r3, [r0]",
        "strb.w r3, [sp, #0x0e]",
        "movs r3, #2",
        "strb r3, [r0]",
        # Init before/after sentinels to 0xDEAD
        "movw r3, #0xdead",
        "strh.w r3, [sp, #0x08]",
        "strh.w r3, [sp, #0x0a]",
        # Read 0x8200 BEFORE init via CCI_Read_2B_2B (0x00410898)
        "movw r0, #0x8200",
        "add r1, sp, #0x08",
        "bl #0x00410898",
        # Script walk: r4=script_ptr, r5=&cci_req, r6=ok_cnt, r7=err_cnt
        "ldr.w r4, POOL(5)",
        "add r4, r9",
        "movs r6, #0",
        "movs r7, #0",
        "loop_ois:",
        "ldrh r10, [r4], #2",
        "movw r3, #0xffff",
        "cmp r10, r3",
        "beq done_ois",
        "movw r3, #0xfffe",
        "cmp r10, r3",
        "bne mode_a_reg",
        # Mode B: 1B-addr raw byte stream (flags=0, dlen<=9)
        "ldrb r0, [r4], #1",       # opcode (0x80 or 0x88)
        "adds r4, r4, #1",         # skip pad
        "ldrh r1, [r4], #2",       # va_lo
        "ldrh r2, [r4], #2",       # va_hi
        "orr.w r10, r1, r2, lsl #16",
        "add r10, r9",             # r10 = slid data ptr
        "ldrh r8, [r4], #2",       # r8 = remaining bytes
        "movs r3, #0",
        "str r3, [r5, #0x0c]",     # flags = 0 (addr_len = 1)
        "strh.w r0, [r5, #0x1c]",  # reg_addr = 0x80 or 0x88
        "stream_loop:",
        "cmp r8, #0",
        "beq loop_ois",
        "mov r11, r8",
        "cmp r11, #9",
        "it hi",
        "movhi r11, #9",
        "str.w r10, [r5, #0x14]",
        "strh.w r11, [r5, #0x1e]",
        "bl send_cci_retry",
        "add r10, r11",
        "sub.w r8, r8, r11",
        "b stream_loop",
        # Mode A: 2B-addr inline register write (flags=2, dlen<=8)
        "mode_a_reg:",
        "ldrb r11, [r4], #1",
        "movs r3, #2",
        "str r3, [r5, #0x0c]",     # flags = 2 (addr_len = 2)
        "str r4, [r5, #0x14]",
        "strh.w r10, [r5, #0x1c]",
        "strh.w r11, [r5, #0x1e]",
        "bl send_cci_retry",
        "add r4, r11",
        "b loop_ois",
        "done_ois:",
        # Read 0x8200 AFTER init via CCI_Read_2B_2B (0x00410898)
        "movw r0, #0x8200",
        "add r1, sp, #0x0a",
        "bl #0x00410898",
        # OP3 kernel check: if (after & 0xFBFF) == 0x0A75 -> write OIS centering lock 0x847F = 0x0D0D
        "ldrh.w r0, [sp, #0x0a]",
        "bic.w r0, r0, #0x400",
        "movw r3, #0x0a75",
        "cmp r0, r3",
        "bne skip_center",
        "movw r3, #0x0d0d",
        "strh.w r3, [sp, #0x10]",
        "movs r3, #2",
        "str r3, [r5, #0x0c]",     # flags = 2 (2B addr)
        "add r3, sp, #0x10",
        "str r3, [r5, #0x14]",
        "movw r3, #0x847f",
        "strh.w r3, [r5, #0x1c]",
        "movs r3, #2",
        "strh.w r3, [r5, #0x1e]",
        "bl send_cci_retry",
        "skip_center:",
        # Always-level ETW log via 0x004055d0(desc, fmt, before, after, ok_cnt, err_cnt)
        "ldr.w r0, POOL(6)",
        "add r0, r9",
        "ldr.w r1, POOL(7)",
        "add r1, r9",
        "ldrh.w r2, [sp, #0x08]",
        "ldrh.w r3, [sp, #0x0a]",
        "str r6, [sp, #0x00]",
        "str r7, [sp, #0x04]",
        "bl #0x004055d0",
        # Restore g_i2c_addr, g_addr_type, g_data_type
        "ldr.w r0, POOL(1)",
        "add r0, r9",
        "ldrb.w r3, [sp, #0x0c]",
        "strb r3, [r0]",
        "ldr.w r0, POOL(2)",
        "add r0, r9",
        "ldrb.w r3, [sp, #0x0d]",
        "strb r3, [r0]",
        "ldr.w r0, POOL(3)",
        "add r0, r9",
        "ldrb.w r3, [sp, #0x0e]",
        "strb r3, [r0]",
        "movs r0, #1",
        "add sp, #0x44",
        "pop.w {r4, r5, r6, r7, r8, r9, r10, r11, pc}",
        # Shared helper: up to 3 retries of CCI_Write(r5), updates r6 (ok_cnt) / r7 (err_cnt)
        "send_cci_retry:",
        "push {r4, lr}",
        "movs r4, #3",
        "retry_loop:",
        "mov r0, r5",
        "bl #0x0041e6ec",
        "cbnz r0, retry_ok",
        "subs r4, r4, #1",
        "bne retry_loop",
        "adds r7, r7, #1",
        "pop {r4, pc}",
        "retry_ok:",
        "adds r6, r6, #1",
        "pop {r4, pc}",
    ]
    code, _ = assemble_with_pool(VA_OIS_INIT, ois_asm, ois_pool, 0x0040B4E8 - VA_OIS_INIT)
    pe.patch(VA_OIS_INIT, code)
    pe.patch(VA_INITREGS, bytes(ks.asm(f"b.w #0x{VA_OIS_INIT:08x}", VA_INITREGS)[0]))

    wf_pool = [
        VA_WRITEFOC1,   # 0: anchor VA
        0x0044CFC8,     # 1: g_cci_bus_handle (u32)
        VA_AF_LOGCNT,   # 2: u32 log counter
        0x0042F9C0,     # 3: ETW Always EVENT_DESCRIPTOR
        VA_FMT_AF,      # 4: "[BU63165 AF] v5 WriteFocus dac=%d (0x%x) ok=%d"
    ]

    # Stack frame: push.w {r4, r5, r6, r7, r9, lr} (24 B) + sub sp, #0x40 (64 B) = 88 B (8-byte aligned!)
    #   [sp + 0x00] = ETW arg5 (ok)
    #   [sp + 0x04..0x07] = 4-byte wire payload {0x90, 0x00, hi, lo}
    #   [sp + 0x10..0x3F] = clean zero-init 48-byte cci_req (r7 = sp + 0x10)
    wf_asm = [
        "wf_anchor:",
        "push.w {r4, r5, r6, r7, r9, lr}",
        "sub sp, #0x40",
        "mov r4, r1",          # dac (u16)
        "mov r5, r3",          # delay_us (u32)
        "adr.w r9, wf_anchor",
        "ldr.w r3, POOL(0)",
        "sub.w r9, r9, r3",    # r9 = exact ASLR slide!
        # Zero-init 48-byte stack cci_req at r7 = sp + 0x10
        "add r7, sp, #0x10",
        "movs r3, #0",
        "movs r2, #0",
        "zero_req_wf:",
        "str r3, [r7, r2]",
        "adds r2, r2, #4",
        "cmp r2, #0x30",
        "blo zero_req_wf",
        # Build 4-byte payload {0x90, 0x00, (dac>>8)&0xFF, dac&0xFF} at [sp + 4]
        "movs r3, #0x90",
        "strb r3, [sp, #4]",
        "movs r3, #0",
        "strb r3, [sp, #5]",
        "lsrs r3, r4, #8",
        "strb r3, [sp, #6]",
        "strb r4, [sp, #7]",
        # Populate 48-byte cci_req (flags=0 -> 1B addr 0xF0 + 4B data = 5B atomic I2C burst!)
        "mov.w r3, #0x190",
        "str r3, [r7, #0x04]",
        "movs r3, #0x1c",
        "strb r3, [r7, #0x08]",
        "add r3, sp, #4",
        "str r3, [r7, #0x14]",
        "movs r3, #0xf0",
        "strh r3, [r7, #0x1c]",
        "movs r3, #4",
        "strh r3, [r7, #0x1e]",
        "movs r3, #1",
        "strh r3, [r7, #0x20]",
        "ldr.w r3, POOL(1)",
        "add r3, r9",
        "ldr r3, [r3]",
        "str r3, [r7, #0x2c]",
        # Single atomic CCI_Write(r7) call!
        "mov r0, r7",
        "bl #0x0041e6ec",
        "mov r6, r0",
        # If ok != 0 && delay_us != 0 -> exact microsecond settling delay via 0x00405A6C(delay_us)
        "cbz r6, wf_log",
        "cbz r5, wf_log",
        "mov r0, r5",
        "bl #0x00405a6c",
        "wf_log:",
        # Log first 20 calls via 0x004055d0(desc, fmt, dac, dac, ok)
        "ldr.w r7, POOL(2)",
        "add r7, r9",
        "ldr r3, [r7]",
        "cmp r3, #20",
        "bhs wf_ret",
        "adds r3, r3, #1",
        "str r3, [r7]",
        "ldr.w r0, POOL(3)",
        "add r0, r9",
        "ldr.w r1, POOL(4)",
        "add r1, r9",
        "mov r2, r4",
        "mov r3, r4",
        "str r6, [sp, #0]",
        "bl #0x004055d0",
        "wf_ret:",
        "mov r0, r6",
        "add sp, #0x40",
        "pop.w {r4, r5, r6, r7, r9, pc}",
    ]
    code, _ = assemble_with_pool(VA_WRITEFOC1, wf_asm, wf_pool, 0x0040B29A - VA_WRITEFOC1)
    pe.patch(VA_WRITEFOC1, code)
    pe.patch(VA_WRITEFOC2, bytes(ks.asm(f"b.w #0x{VA_WRITEFOC1:08x}", VA_WRITEFOC2)[0]))


def main():
    ap = argparse.ArgumentParser(description="Rear camera colors and autofocus for the OnePlus 3")
    ap.add_argument("--in-sys", type=Path, required=True, help="output of patch_ov16860_to_imx298.py")
    ap.add_argument("--op3-lib-dir", type=Path, required=True,
                    help="folder with libchromatix_imx298_common.so, libchromatix_imx298_default_preview.so "
                         "and libois_rohm_bu63165gwl.so from /system/vendor/lib")
    ap.add_argument("--out-sys", type=Path, required=True)
    args = ap.parse_args()
    lib = args.op3_lib_dir
    pe = PEImage(read_checked(args.in_sys, IN_SHA))
    patch_color(pe, read_checked(lib / "libchromatix_imx298_common.so", COMMON_SHA),
                read_checked(lib / "libchromatix_imx298_default_preview.so", PREVIEW_SHA))
    patch_focus(pe, read_checked(lib / "libois_rohm_bu63165gwl.so", OIS_SHA))
    write_checked(args.out_sys, pe.finish(), OUT_SHA)


if __name__ == "__main__":
    main()
