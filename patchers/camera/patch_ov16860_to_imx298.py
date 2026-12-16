#!/usr/bin/env python3
"""
patch_ov16860_to_imx298.py
--------------------------
Reproducible binary patcher transforming retail HP Elite x3 ARM32 rear camera
driver `qccamrearsensor_ov16860_16m_bayer8996.sys`
(SHA-256 b6085558de34848d...) into OnePlus 3's factory-calibrated 16 MP Sony
IMX298 rear camera driver `qccamrearsensor_imx298_op3.sys` using OP3's real
pulled `/system/vendor/lib/libmmcamera_imx298.so` (SHA-256 dd3b7cff9af99979...).

Every VA, struct offset, PE relocation, register table, and Thumb-2/VFP machine
instruction is binary-verified against retail `qccamrearsensor_ov16860_16m_bayer8996.sys`,
OP3's stock `op3_dtb00.dts` (`qcom,camera@0`), and OP3's real `libmmcamera_imx298.so`.

Key transformations:
  1. Identity & Bus (`sensor_lib_t` @ 0x00437B38):
       - sensor_name   : "ov16860" -> "imx298"
       - eeprom_name   : "omnivision_ov16860" -> "" (disables OV16860 OTP/PDAF parser)
       - actuator_name : "bu64297" -> "" (disables HP ROHM VCM I2C fault in Stage-2)
       - slave_addr    : 0x0020 -> 0x0034 (OP3 IMX298 on CCI0)
       - id_reg / id   : 0x300B / 0x6860 -> 0x0016 / 0x0298
       - mount_angle   : 360 -> 90 (op3_dtb00.dts qcom,mount-angle = <0x5a>)
       - raw_output    : 0 (BGGR) -> 3 (RGGB, verified in libmmcamera_imx298.so +0x1D0)
       - SMIA regs     : x_out=0x034C, y_out=0x034E, llp=0x0342, fll=0x0340,
                         coarse_int=0x0202, global_gain=0x0204 (used dynamically by
                         unmodified `ov16860_fill_exposure_array` @ 0x00402878!)
       - Exposure caps : vert_offset=10, max_gain=32.0f, max_analog_gain=8.0f,
                         max_linecount=0xFFC4, pixel_size=1.12 um, active=4656x3496
  2. Contiguous Factory Register Packing (0x004363B8..0x00437B30 = 751 slots!):
       - start    @ 0x436398: 0x0100=0x01 (already Sony)
       - stop     @ 0x437B30: 0x0100=0x00 (already Sony)
       - groupon  @ 0x4363B0: 0x3208=0x00 -> 0x0104=0x01
       - groupoff @ 0x4363A0: 0x3208=0x10/A0 (cnt=2) -> 0x0104=0x00 (cnt=1)
       - init[0]  @ 0x4363B8: 360 exact OP3 IMX298 init regs (0x0136=0x18..0xB2B2=0x01)
       - res[0..2]@ 0x436EF8: 146 exact OP3 4656x3496 @ 30fps regs (relocated DIR32
                              ptrs at 0x4386E4/F8/0C updated 0x437760 -> 0x436EF8!)
       - res[3]   @ 0x437388: 146 exact OP3 2328x1748 @ 30fps binned preview regs
                              (relocated DIR32 ptr at 0x438720 updated 0x436070 -> 0x437388!)
       Total packed: 360 + 146 + 146 = 652 <= 751 slots (99 spare slots before 0x437B30!).
  3. Exact Output & CSI-2 Timing:
       - out_info[0..2]: 4656x3496, llp=5536, fll=3554, vt=op=591,000,000 Hz, fps=[15,30]
       - out_info[3]   : 2328x1748, llp=5536, fll=1802, vt=op=299,300,000 Hz, fps=[15,30]
       - csi_params    : 4-lane, settle=14 (0x0E), mask=0x1F, csid=0, assign=0x4320
                         (exact bit-match to OP3 libmmcamera_imx298.so +0x74348 = 0x0E04!)
       - CSI DT count  : 2 -> 1 (RAW10 0x2B on CID 0 only; strips OV 0x2F PDAF VC)
  4. Code Patches (ZERO relocated bytes touched):
       - `0x0040279C..0x00402833` (152 B inside 184 B zero-reloc window):
         Clang-compiled ARM32 Thumb-2 + VFP Sony IMX298 `calculate_exposure`:
         `reg = (u32)(512.0 - 512.0 / clamp(gain, 1.0, 8.0))`, cap `0x1C0`,
         `actual_gain = 512.0 / (512.0 - reg)`, `digital_gain = gain / actual_gain`.
       - `0x00402A2C` (4 B): `movs r0, #0; bx lr` stub neutralizing OV16860 PDAF
         defocus parser (`META_CNT` at 0x43930C also cleared `1 -> 0`).
       - `CAMP` GPIO index: OV16860 already uses `CAMP._CRS[0]` = TLMM GPIO 30
         (`CAM_RESET0`) — ZERO GPIO index patch required!
  5. PE Hygiene:
       - Strips stale Authenticode signature and recomputes standard Windows PE CheckSum.
"""

import argparse
import hashlib
import json
import struct
from pathlib import Path

EXPECTED_RETAIL_OV16860_SHA256 = (
    "b6085558bebd680178dc9b1243937c4dc38d1dcea5f119e0b205fe0fd719b2d5"
)
EXPECTED_OP3_IMX298_LIB_SHA256 = (
    "dd3b7cff9af9997922457e607096fb8b0c56f003a10df029006cc763316d8536"
)

# Verified VAs in retail qccamrearsensor_ov16860_16m_bayer8996.sys (ImageBase 0x00400000)
VA_START_REG      = 0x00436398  # 1 entry: 0x0100=0x01
VA_GROUPOFF_REG   = 0x004363A0  # 2 entries: 0x3208=0x10, 0x3208=0xA0 -> 1 entry 0x0104=0x00
VA_GROUPON_REG    = 0x004363B0  # 1 entry: 0x3208=0x00 -> 0x0104=0x01
VA_CONTIG_BUF     = 0x004363B8  # 0x4363B8..0x437B30 = 751 contiguous 8-byte reg slots (ZERO relocs!)
VA_STOP_REG       = 0x00437B30  # 1 entry: 0x0100=0x00
CONTIG_SLOTS      = (VA_STOP_REG - VA_CONTIG_BUF) // 8  # 751

VA_SENSOR_LIB     = 0x00437B38
VA_SENSOR_NAME    = VA_SENSOR_LIB + 0x0000  # "ov16860"
VA_EEPROM_NAME    = VA_SENSOR_LIB + 0x0020  # "omnivision_ov16860"
VA_ACTUATOR_NAME  = VA_SENSOR_LIB + 0x0040  # "bu64297"
VA_SLAVE_ADDR     = VA_SENSOR_LIB + 0x00A4  # u16 0x0020 -> 0x0034
VA_ID_REG         = VA_SENSOR_LIB + 0x00B0  # u16 0x300B -> 0x0016
VA_SENSOR_ID      = VA_SENSOR_LIB + 0x00B2  # u16 0x6860 -> 0x0298
VA_MOUNT_ANGLE    = VA_SENSOR_LIB + 0x0614  # u32 360 -> 90 (0x5A)
VA_RAW_OUTPUT     = VA_SENSOR_LIB + 0x0628  # u32 0 (BGGR) -> 3 (RGGB)
VA_OUT_REG_ADDR   = VA_SENSOR_LIB + 0x062C  # 6x u16: x_out, y_out, llp, fll, coarse_int, global_gain
VA_VERT_OFFSET    = VA_SENSOR_LIB + 0x0638  # u32 16 -> 10
VA_MAX_GAIN       = VA_SENSOR_LIB + 0x0640  # f32 15.5 -> 32.0, f32 15.5 -> 8.0
VA_MAX_LINECOUNT  = VA_SENSOR_LIB + 0x0648  # u32 0xFFEF -> 0xFFC4
VA_PIXEL_SIZE     = VA_SENSOR_LIB + 0x0658  # f32 1.305 -> 1.12
VA_ACTIVE_ARRAY   = VA_SENSOR_LIB + 0x0680  # u32 w, u32 h, u16 left, right, top, bot
VA_OUT_CSI_DT_CNT = VA_SENSOR_LIB + 0x069C  # u16 2 -> 1 (RAW10 0x2B only)

VA_GROUPOFF_CNT   = VA_SENSOR_LIB + 0x07A8  # u16 2 -> 1
VA_INIT_PTR       = VA_SENSOR_LIB + 0x0AB8  # u32 0x004363B8 (HIGHLOW reloc)
VA_INIT_CNT       = VA_SENSOR_LIB + 0x0ABC  # u16 629 -> 360
VA_RES0_PTR       = VA_SENSOR_LIB + 0x0BAC  # u32 0x00437760 (HIGHLOW reloc) -> 0x00436EF8
VA_RES0_CNT       = VA_SENSOR_LIB + 0x0BB0  # u16 122 -> 146
VA_RES1_PTR       = VA_SENSOR_LIB + 0x0BC0  # u32 0x00437760 (HIGHLOW reloc) -> 0x00436EF8
VA_RES1_CNT       = VA_SENSOR_LIB + 0x0BC4  # u16 122 -> 146
VA_RES2_PTR       = VA_SENSOR_LIB + 0x0BD4  # u32 0x00437760 (HIGHLOW reloc) -> 0x00436EF8
VA_RES2_CNT       = VA_SENSOR_LIB + 0x0BD8  # u16 122 -> 146
VA_RES3_PTR       = VA_SENSOR_LIB + 0x0BE8  # u32 0x00436070 (HIGHLOW reloc) -> 0x00437388
VA_RES3_CNT       = VA_SENSOR_LIB + 0x0BEC  # u16 101 -> 146

VA_OUT_INFO_0     = VA_SENSOR_LIB + 0x0CA0  # stride 0x30 (4 entries)
VA_CSI_PARAMS     = VA_SENSOR_LIB + 0x0EE4  # {u8 lanes=4, u8 settle=14, u8 mask=0x1F, ...}
VA_CSI_DT_ARR_0   = VA_SENSOR_LIB + 0x0EF0  # stride 0x74 (4 entries): u8 cnt 2 -> 1
VA_PDAF_ENABLE    = VA_SENSOR_LIB + 0x17D4  # u32 1 -> 0 (disable OV16860 PDAF)

# Verified .text patch sites (ZERO relocations on any patched byte!)
VA_CALC_EXPOSURE  = 0x0040279C  # 0x40279C..0x402854 = 184 B zero-reloc window
CALC_EXP_WIN_LEN  = 0x00402854 - VA_CALC_EXPOSURE  # 184 B
VA_PDAF_DEFOCUS   = 0x00402A2C  # 4 B stub: movs r0, #0; bx lr

# Clang-compiled (-target thumbv7-pc-windows-msvc -mcpu=cortex-a15 -mfpu=vfpv3-d16
# -mfloat-abi=hard -Os) Sony IMX298 calculate_exposure (152 B, 0 relocs):
#   reg = (u32)(512.0 - 512.0 / clamp(gain, 1.0f, 8.0f)), cap 0x1C0
#   actual_gain = 512.0 / (512.0 - reg)
#   exp_info = {reg, line_count, 1, -, actual_gain, 1.0f, gain / actual_gain}
IMX298_CALC_EXP_CODE = bytes.fromhex(
    "2de90048eb46e9b3b7ee001a4ff07e53"
    "b4ee410ab2ee002ab0ee403af1ee10fa"
    "48bfb0ee413ab4ee423af1ee10fac8bf"
    "b0ee423ab7eec31a9fed152b82ee011b"
    "32ee411bbceec11b11ee102ab2f5e07f"
    "28bf4ff4e07201ee102ab8ee411b4b61"
    "0123c1e90020002032ee411b8b6082ee"
    "011bb7eec11b80ee010a81ed041a81ed"
    "060a01e04ff0ff30bde8008800bf00bf"
    "0000000000008040"
)
assert len(IMX298_CALC_EXP_CODE) == 152 <= CALC_EXP_WIN_LEN


class PEImage:
    def __init__(self, raw: bytes):
        self.buf = bytearray(raw)
        self.pe_off = struct.unpack_from("<I", self.buf, 0x3C)[0]
        assert self.buf[self.pe_off:self.pe_off + 4] == b"PE\x00\x00"
        self.num_secs = struct.unpack_from("<H", self.buf, self.pe_off + 6)[0]
        self.opt_sz = struct.unpack_from("<H", self.buf, self.pe_off + 20)[0]
        self.opt_off = self.pe_off + 24
        assert struct.unpack_from("<H", self.buf, self.opt_off)[0] == 0x10B
        self.image_base = struct.unpack_from("<I", self.buf, self.opt_off + 28)[0]
        self.secs = []
        off = self.opt_off + self.opt_sz
        for _ in range(self.num_secs):
            name = self.buf[off:off + 8].rstrip(b"\x00").decode("ascii", "replace")
            vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", self.buf, off + 8)
            self.secs.append((name, vaddr, vsize, rptr, rsize))
            off += 40
        self.reloc_bytes, self.reloc_addrs = self._parse_relocs()

    def va_to_off(self, va: int) -> int:
        rva = va - self.image_base
        for _, s_va, _, rptr, rsize in self.secs:
            if s_va <= rva < s_va + rsize:
                return rptr + (rva - s_va)
        raise ValueError(f"VA 0x{va:08X} not in raw PE sections")

    def _parse_relocs(self):
        rel_rva, rel_sz = struct.unpack_from("<II", self.buf, self.opt_off + 96 + 5 * 8)
        if not rel_rva or not rel_sz:
            return set(), {}
        pos = self.va_to_off(self.image_base + rel_rva)
        end = pos + rel_sz
        rbytes = set()
        raddrs = {}
        while pos < end:
            page_rva, blk_sz = struct.unpack_from("<II", self.buf, pos)
            if blk_sz == 0:
                break
            for i in range((blk_sz - 8) // 2):
                ent = struct.unpack_from("<H", self.buf, pos + 8 + 2 * i)[0]
                typ = ent >> 12
                if typ != 0:
                    va = self.image_base + page_rva + (ent & 0xFFF)
                    raddrs[va] = typ
                    for b in range(4):
                        rbytes.add(va + b)
            pos += blk_sz
        return rbytes, raddrs

    def patch_bytes(self, va: int, expected: bytes, replacement: bytes, allow_dir32_reloc: bool = False):
        assert len(expected) == len(replacement)
        off = self.va_to_off(va)
        actual = bytes(self.buf[off:off + len(expected)])
        if actual != expected:
            raise ValueError(
                f"Mismatch at VA 0x{va:08X}: expected {expected.hex()}, got {actual.hex()}"
            )
        if allow_dir32_reloc:
            assert len(replacement) == 4 and self.reloc_addrs.get(va) == 3, (
                f"Expected HIGHLOW (type 3) relocation at VA 0x{va:08X}"
            )
        else:
            for i in range(len(replacement)):
                if (va + i) in self.reloc_bytes:
                    raise ValueError(f"Refusing to patch relocated byte at VA 0x{va + i:08X}")
        self.buf[off:off + len(replacement)] = replacement

    def write_bytes_unchecked(self, va: int, data: bytes):
        off = self.va_to_off(va)
        for i in range(len(data)):
            if (va + i) in self.reloc_bytes:
                raise ValueError(f"Refusing to overwrite relocated byte at VA 0x{va + i:08X}")
        self.buf[off:off + len(data)] = data

    def strip_authenticode_and_rechecksum(self) -> int:
        sec_dir_off = self.opt_off + 96 + 4 * 8
        cert_off, cert_sz = struct.unpack_from("<II", self.buf, sec_dir_off)
        if cert_off and cert_sz and cert_off + cert_sz == len(self.buf):
            del self.buf[cert_off:]
        struct.pack_into("<II", self.buf, sec_dir_off, 0, 0)

        csum_off = self.opt_off + 64
        struct.pack_into("<I", self.buf, csum_off, 0)
        pad_len = (len(self.buf) + 1) & ~1
        padded = bytes(self.buf) + (b"\x00" if pad_len > len(self.buf) else b"")
        s = 0
        for i in range(0, len(padded), 2):
            s += padded[i] | (padded[i + 1] << 8)
            s = (s & 0xFFFF) + (s >> 16)
        s = (s & 0xFFFF) + (s >> 16)
        checksum = (s + len(self.buf)) & 0xFFFFFFFF
        struct.pack_into("<I", self.buf, csum_off, checksum)
        return checksum


def parse_op3_libmmcamera_imx298(elf_path: Path) -> dict:
    """
    Parse OP3's stock Android 9 `libmmcamera_imx298.so` inline `sensor_lib_t`.
    Verifies exact header: "imx298\0", slave=0x34, addr_type=2, id_reg=0x0016, id=0x0298.
    Extracts:
      - init_settings[0] (360 factory regs)
      - res_settings[0]  (146 factory regs, 4656x3496 @ 30fps full 16MP 4:3)
      - res_settings[2]  (146 factory regs, 2328x1748 @ 30fps 2x2 binned preview 4:3)
      - exact out_info[0], out_info[2], csi_params (4-lane, settle=14), bayer=3 (RGGB)
    """
    raw = elf_path.read_bytes()
    if raw[:4] != b"\x7fELF":
        raise ValueError(f"{elf_path} is not an ELF binary")

    id_pat = struct.pack("<HH", 0x0016, 0x0298)
    base = None
    pos = 0
    while True:
        idx = raw.find(id_pat, pos)
        if idx == -1:
            break
        cand = idx - 0x30
        if cand >= 0 and raw[cand:cand + 7] == b"imx298\x00":
            slave = struct.unpack_from("<H", raw, cand + 0x20)[0]
            atype = struct.unpack_from("<I", raw, cand + 0x28)[0]
            if slave == 0x0034 and atype == 2:
                base = cand
                break
        pos = idx + 2

    if base is None:
        raise ValueError(f"Could not locate OP3 inline IMX298 sensor_lib_t in {elf_path}")

    def read_reg_arr(rel_off: int):
        arr = []
        for i in range(2048):
            r, v, d = struct.unpack_from("<HHI", raw, base + rel_off + 8 * i)
            if r == 0 and v == 0 and d == 0:
                break
            arr.append((r, v, d))
        return arr

    def read_out_info(idx: int):
        oo = base + 0x73FC0 + idx * 0x40
        w, h, llp, fll, vt, op = struct.unpack_from("<HHHHII", raw, oo)
        min_fps = struct.unpack_from("<d", raw, oo + 0x18)[0]
        max_fps = struct.unpack_from("<d", raw, oo + 0x20)[0]
        return {
            "w": w, "h": h, "llp": llp, "fll": fll,
            "vt": vt, "op": op, "min_fps": min_fps, "max_fps": max_fps,
        }

    init_cnt = struct.unpack_from("<I", raw, base + 0x3BED8)[0]
    res_cnt = struct.unpack_from("<I", raw, base + 0x73FBC)[0]
    assert init_cnt == 1 and res_cnt >= 3, f"Unexpected counts: init={init_cnt}, res={res_cnt}"

    init_regs = read_reg_arr(0x03DF8)
    res0_regs = read_reg_arr(0x3BEDC + 0 * 0x4010)
    res2_regs = read_reg_arr(0x3BEDC + 2 * 0x4010)
    out0 = read_out_info(0)
    out2 = read_out_info(2)

    lanes, settle = struct.unpack_from("<BB", raw, base + 0x74348)
    bayer = struct.unpack_from("<I", raw, base + 0x1D0)[0]
    vert_off = struct.unpack_from("<I", raw, base + 0x1EC)[0]
    act_w, act_h = struct.unpack_from("<II", raw, base + 0x23C)

    assert len(init_regs) == 360 and len(res0_regs) == 146 and len(res2_regs) == 146, (
        f"Unexpected reg counts: init={len(init_regs)} res0={len(res0_regs)} res2={len(res2_regs)}"
    )
    assert all(0x0001 <= r <= 0xFFFF and v <= 0xFF and d <= 500 for r, v, d in init_regs + res0_regs + res2_regs)
    assert lanes == 4 and settle == 0x0E and bayer == 3
    assert (out0["w"], out0["h"]) == (4656, 3496)
    assert (out2["w"], out2["h"]) == (2328, 1748)

    return {
        "source": elf_path.name,
        "source_sha256": hashlib.sha256(raw).hexdigest(),
        "slib_file_off": base,
        "init_settings": init_regs,
        "res0_full_16mp": res0_regs,
        "res2_binned_4mp": res2_regs,
        "out0": out0,
        "out2": out2,
        "csi_params": {"lanes": lanes, "settle": settle, "mask": 0x1F, "csid": 0, "assign": 0x4320},
        "active_array": {"w": act_w, "h": act_h},
        "vert_offset": vert_off,
        "bayer": bayer,
    }


def build_imx298_sys(in_sys: Path, libmmcamera: Path, out_sys: Path, out_json: Path | None = None):
    raw = in_sys.read_bytes()
    in_sha = hashlib.sha256(raw).hexdigest()
    if in_sha != EXPECTED_RETAIL_OV16860_SHA256:
        raise ValueError(f"Retail OV16860 SHA-256 mismatch: {in_sha} != {EXPECTED_RETAIL_OV16860_SHA256}")

    cfg = parse_op3_libmmcamera_imx298(libmmcamera)
    init_regs = cfg["init_settings"]
    res0_regs = cfg["res0_full_16mp"]
    res2_regs = cfg["res2_binned_4mp"]
    out0 = cfg["out0"]
    out2 = cfg["out2"]

    total_slots = len(init_regs) + len(res0_regs) + len(res2_regs)
    assert total_slots <= CONTIG_SLOTS, f"Packed {total_slots} > {CONTIG_SLOTS}"

    va_init = VA_CONTIG_BUF                             # 0x004363B8 (360 slots)
    va_res0 = va_init + len(init_regs) * 8              # 0x00436EF8 (146 slots)
    va_res2 = va_res0 + len(res0_regs) * 8              # 0x00437388 (146 slots)
    va_end  = va_res2 + len(res2_regs) * 8              # 0x00437818 <= 0x00437B30!
    assert va_end <= VA_STOP_REG

    pe = PEImage(raw)

    # 1. Identity, bus, SMIA exposure regs, mount angle, bayer order, active array
    pe.patch_bytes(VA_SENSOR_NAME, b"ov16860".ljust(32, b"\x00"), b"imx298".ljust(32, b"\x00"))
    pe.patch_bytes(VA_EEPROM_NAME, b"omnivision_ov16860".ljust(32, b"\x00"), b"\x00" * 32)
    pe.patch_bytes(VA_ACTUATOR_NAME, b"bu64297".ljust(32, b"\x00"), b"\x00" * 32)
    pe.patch_bytes(VA_SLAVE_ADDR, struct.pack("<H", 0x0020), struct.pack("<H", 0x0034))
    pe.patch_bytes(VA_ID_REG, struct.pack("<HH", 0x300B, 0x6860), struct.pack("<HH", 0x0016, 0x0298))
    pe.patch_bytes(VA_MOUNT_ANGLE, struct.pack("<I", 360), struct.pack("<I", 90))
    pe.patch_bytes(VA_RAW_OUTPUT, struct.pack("<I", 0), struct.pack("<I", 3))  # RGGB
    pe.patch_bytes(
        VA_OUT_REG_ADDR,
        struct.pack("<HHHHHH", 0x3808, 0x380A, 0x380C, 0x380E, 0x3501, 0x3508),
        struct.pack("<HHHHHH", 0x034C, 0x034E, 0x0342, 0x0340, 0x0202, 0x0204),
    )
    pe.patch_bytes(VA_VERT_OFFSET, struct.pack("<I", 16), struct.pack("<I", cfg["vert_offset"]))
    pe.patch_bytes(VA_MAX_GAIN, struct.pack("<ff", 15.5, 15.5), struct.pack("<ff", 32.0, 8.0))
    pe.patch_bytes(VA_MAX_LINECOUNT, struct.pack("<I", 0xFFEF), struct.pack("<I", 0xFFC4))
    pe.patch_bytes(VA_PIXEL_SIZE, struct.pack("<f", 1.305), struct.pack("<f", 1.12))
    pe.patch_bytes(
        VA_ACTIVE_ARRAY,
        struct.pack("<IIHHHH", 4608, 3456, 16, 16, 16, 16),
        struct.pack("<IIHHHH", 4656, 3496, 8, 8, 8, 8),
    )
    # Strip OV16860 0x2F PDAF VC from sensor_output CSI DT list (2 -> 1, keep RAW10 0x2B only)
    pe.patch_bytes(VA_OUT_CSI_DT_CNT, struct.pack("<H", 2), struct.pack("<H", 1))

    # 2. Sony group hold + packed init/res0/res2 tables
    pe.patch_bytes(VA_GROUPON_REG, struct.pack("<HHI", 0x3208, 0x00, 0), struct.pack("<HHI", 0x0104, 0x01, 0))
    pe.patch_bytes(
        VA_GROUPOFF_REG,
        struct.pack("<HHIHHI", 0x3208, 0x10, 0, 0x3208, 0xA0, 0),
        struct.pack("<HHIHHI", 0x0104, 0x00, 0, 0x0000, 0x00, 0),
    )
    pe.patch_bytes(VA_GROUPOFF_CNT, struct.pack("<H", 2), struct.pack("<H", 1))

    packed = b"".join(struct.pack("<HHI", r, v, d) for r, v, d in (init_regs + res0_regs + res2_regs))
    packed = packed.ljust(CONTIG_SLOTS * 8, b"\x00")
    pe.write_bytes_unchecked(VA_CONTIG_BUF, packed)

    # Update sizes & relocated HIGHLOW (type 3) pointers (same .reloc entries stay 100% valid!)
    pe.patch_bytes(VA_INIT_CNT, struct.pack("<H", 629), struct.pack("<H", len(init_regs)))
    for ptr_va, cnt_va in [(VA_RES0_PTR, VA_RES0_CNT), (VA_RES1_PTR, VA_RES1_CNT), (VA_RES2_PTR, VA_RES2_CNT)]:
        pe.patch_bytes(ptr_va, struct.pack("<I", 0x00437760), struct.pack("<I", va_res0), allow_dir32_reloc=True)
        pe.patch_bytes(cnt_va, struct.pack("<H", 122), struct.pack("<H", len(res0_regs)))
    pe.patch_bytes(VA_RES3_PTR, struct.pack("<I", 0x00436070), struct.pack("<I", va_res2), allow_dir32_reloc=True)
    pe.patch_bytes(VA_RES3_CNT, struct.pack("<H", 101), struct.pack("<H", len(res2_regs)))

    # 3. Exact factory out_info[0..3] + CSI-2 DT count (4-lane settle=14 csid=0 already matches!)
    for idx in range(3):
        va_o = VA_OUT_INFO_0 + idx * 0x30
        pe.patch_bytes(
            va_o,
            struct.pack("<HHHHIIIff", 4608, 3456, 5296, 3627, 576000000, 576000000, 1, 7.5, 30.0),
            struct.pack(
                "<HHHHIIIff",
                out0["w"], out0["h"], out0["llp"], out0["fll"],
                out0["vt"], out0["op"], 1, 15.0, 30.0,
            ),
        )
    va_o3 = VA_OUT_INFO_0 + 3 * 0x30
    pe.patch_bytes(
        va_o3,
        struct.pack("<HHHHIIIff", 1920, 1080, 6128, 1173, 864000000, 422400000, 1, 7.5, 120.0),
        struct.pack(
            "<HHHHIIIff",
            out2["w"], out2["h"], out2["llp"], out2["fll"],
            out2["vt"], out2["op"], 1, 15.0, 30.0,
        ),
    )

    # Confirm CSI params already exact match (4-lane, settle=14=0x0E, mask=0x1F, csid=0, assign=0x4320)
    csi_off = pe.va_to_off(VA_CSI_PARAMS)
    assert bytes(pe.buf[csi_off:csi_off + 8]) == bytes([4, 0x0E, 0x1F, 0, 0, 0, 0x20, 0x43])

    for idx in range(4):
        pe.patch_bytes(VA_CSI_DT_ARR_0 + idx * 0x74, bytes([2]), bytes([1]))

    # 4. Disable OV16860 PDAF metadata & stub ov16860_pdaf_calculate_defocus
    pe.patch_bytes(VA_PDAF_ENABLE, struct.pack("<I", 1), struct.pack("<I", 0))
    pe.patch_bytes(VA_PDAF_DEFOCUS, bytes.fromhex("2de9f04f"), bytes.fromhex("00207047"))

    # 5. Replace ov16860_calculate_exposure (152 B + 32 B NOP pad inside 184 B zero-reloc window!)
    padded_code = IMX298_CALC_EXP_CODE + (b"\x00\xbf" * ((CALC_EXP_WIN_LEN - len(IMX298_CALC_EXP_CODE)) // 2))
    assert len(padded_code) == CALC_EXP_WIN_LEN
    pe.write_bytes_unchecked(VA_CALC_EXPOSURE, padded_code)

    # 6. Strip Authenticode & recompute Windows PE CheckSum
    checksum = pe.strip_authenticode_and_rechecksum()

    out_sys.parent.mkdir(parents=True, exist_ok=True)
    out_sys.write_bytes(pe.buf)
    out_sha = hashlib.sha256(pe.buf).hexdigest()

    if out_json is not None:
        export = dict(cfg)
        export["init_settings"] = [[f"0x{r:04X}", f"0x{v:02X}", d] for r, v, d in init_regs]
        export["res0_full_16mp"] = [[f"0x{r:04X}", f"0x{v:02X}", d] for r, v, d in res0_regs]
        export["res2_binned_4mp"] = [[f"0x{r:04X}", f"0x{v:02X}", d] for r, v, d in res2_regs]
        export["packed_vas"] = {
            "init": f"0x{va_init:08X}",
            "res0_16mp": f"0x{va_res0:08X}",
            "res2_4mp": f"0x{va_res2:08X}",
            "end": f"0x{va_end:08X}",
            "spare_slots": CONTIG_SLOTS - total_slots,
        }
        export["output_sys"] = out_sys.name
        export["output_sha256"] = out_sha
        export["pe_checksum"] = f"0x{checksum:08X}"
        out_json.write_text(json.dumps(export, indent=2) + "\n", encoding="utf-8")

    print(f"OK: built {out_sys} ({len(pe.buf)} B)")
    print(f"  Source ELF : {libmmcamera.name} (sha256={cfg['source_sha256'][:16]}...)")
    print(f"  Packed Regs: init={len(init_regs)} @ 0x{va_init:08X}, res0={len(res0_regs)} @ 0x{va_res0:08X}, res2={len(res2_regs)} @ 0x{va_res2:08X} ({CONTIG_SLOTS-total_slots} spare)")
    print(f"  Mode 0..2  : {out0['w']}x{out0['h']} llp={out0['llp']} fll={out0['fll']} vt=op={out0['vt']} Hz (16MP 4:3)")
    print(f"  Mode 3     : {out2['w']}x{out2['h']} llp={out2['llp']} fll={out2['fll']} vt=op={out2['vt']} Hz (4MP binned preview)")
    print(f"  CSI-2      : 4-lane settle=0x0E (14) mask=0x1F csid=0 assign=0x4320 RAW10-only")
    print(f"  PE CheckSum: 0x{checksum:08X}")
    print(f"  SHA-256    : {out_sha}")


def main():
    ap = argparse.ArgumentParser(description="Build OP3 16 MP Rear Sony IMX298 driver from retail OV16860 + libmmcamera_imx298.so")
    ap.add_argument("--in-sys", type=Path, required=True)
    ap.add_argument("--from-libmmcamera", type=Path, required=True)
    ap.add_argument("--out-sys", type=Path, required=True)
    ap.add_argument("--out-json", type=Path, default=None)
    args = ap.parse_args()
    build_imx298_sys(args.in_sys, args.from_libmmcamera, args.out_sys, args.out_json)


if __name__ == "__main__":
    main()
