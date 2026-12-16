#!/usr/bin/env python3
"""
patch_imx268_to_imx179_v2.py
----------------------------
Stage-2B factory pixel-streaming patcher transforming retail HP Elite x3 ARM32
front camera driver `qccamfrontsensor_imx268_8m_bayer8996.sys`
(SHA-256 c890d1bf140e6814...) into OnePlus 3's factory-calibrated Sony IMX179
front camera driver `qccamfrontsensor_imx179_op3_stream.sys` using OP3's real
pulled `/system/vendor/lib/libmmcamera_imx179.so` (SHA-256 5a72efe09975ca9c...).

Key upgrades over Stage-2A `--mode probe`:
  - Native parser for OP3's Android 9 Qualcomm inline `sensor_lib_t` ELF format
    (`slib_va = 0x00004008`, stride `0x4010` per `msm_camera_i2c_reg_setting_array`).
  - Injects OP3's exact 60-entry factory IMX179 `3280x2464` @ 29 fps PLL/analog/
    tuning register table directly into `VA_RES_BUF` (0x004342F0, 76 slots — 0
    relocated bytes touched!).
  - Injects OP3's exact factory timing (`llp=3440`, `fll=2518`,
    `vt_pix_clk = op_pix_clk = 251,200,000 Hz`) and MIPI CSI-2 timing
    (`lanes=4`, `settle_cnt=0x0B` [11], `mask=0x1F`, `csid_core=1`, `assign=0x4320`).
  - Retains all verified Stage-2A fixes: slave `0x20`, ID reg `0x0002 == 0x0179`,
    Sony IMX179 gain law `256 - 256/gain` cap `0xE0`, `CAMP` GPIO index `2 -> 1`
    (TLMM GPIO 23), zeroed `eeprom_name`, `META_CNT = 0`, Authenticode stripped,
    and valid Windows PE CheckSum recomputed.
"""

import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

EXPECTED_RETAIL_SHA256 = (
    "c890d1bf140e681475b875d73b0e24ef6f0c56d313dfd3f10726b318759c17bf"
)
EXPECTED_OP3_LIB_SHA256 = (
    "5a72efe09975ca9c43c5c7ba5761928897a64b573a5406420c6949331161b035"
)

# Verified VAs in retail qccamfrontsensor_imx268_8m_bayer8996.sys (ImageBase 0x00400000)
VA_INIT_BUF       = 0x00434088  # 77 entries * 8B = 616 B (0x434088..0x4342F0)
VA_RES_BUF        = 0x004342F0  # 76 entries * 8B = 608 B (0x4342F0..0x434550)
MAX_INIT_SLOTS    = 77
MAX_RES_SLOTS     = 76

VA_SENSOR_LIB     = 0x00434558  # sensor_lib_t base
VA_SENSOR_NAME    = 0x00434558  # +0x000 char[32] "imx268"
VA_EEPROM_NAME    = 0x00434578  # +0x020 char[32] "Sony_imx268_EEPROM"
VA_SLAVE_ADDR     = 0x004345FC  # +0x0A4 u16 0x0034 -> 0x0020 (OP3 IMX179)
VA_ID_REG         = 0x00434608  # +0x0B0 u16 0x0016 -> 0x0002 (IMX179 MODEL_ID)
VA_SENSOR_ID      = 0x0043460A  # +0x0B2 u16 0x0268 -> 0x0179 (IMX179 ID)
VA_MOUNT_ANGLE    = 0x00434B6C  # +0x614 u32 0x168 (360) -> 0x10E (270)
VA_VERT_OFFSET    = 0x00434B90  # +0x638 u32 20 -> 4 (IMX179 vert_offset=4)
VA_MAX_LINECOUNT  = 0x00434BA0  # +0x648 u32 0xFFEB -> 0x7872 (or 0xFFFB; keep >= 0x7872)
VA_SENSOR_DIM_W   = 0x00434BD8  # +0x680 u32 3872 -> 3288 (active array)
VA_SENSOR_DIM_H   = 0x00434BDC  # +0x684 u32 2178 -> 2480 (active array)
VA_INIT_PTR       = 0x00435010  # +0xAB8 u32 0x00434088 (HIGHLOW reloc)
VA_INIT_SIZE      = 0x00435014  # +0xABC u16 77
VA_RES_PTR        = 0x00435104  # +0xBAC u32 0x004342F0 (HIGHLOW reloc)
VA_RES_SIZE       = 0x00435108  # +0xBB0 u16 76
VA_OUT_INFO_0     = 0x004351F8  # +0xCA0 {u16 w, u16 h, u16 llp, u16 fll, u32 vt, u32 op}
VA_CSI_LANE_CNT   = 0x0043543C  # +0xEE4 u8 4
VA_CSI_SETTLE     = 0x0043543D  # +0xEE5 u8 9 -> 0x0B (11, OP3 factory!)
VA_CSI_LANE_MASK  = 0x0043543E  # +0xEE6 u8 0x1F
VA_CSI_CSID_CORE  = 0x00435441  # +0xEE9 u8 2 -> 1 (OP3 CSID1!)
VA_CSI_LANE_ASGN  = 0x00435442  # +0xEEA u16 0x4320
VA_META_W0        = 0x00435CFC  # +0x17A4 u32 3872 -> 3280
VA_META_W1        = 0x00435D0C  # +0x17B4 u32 3872 -> 3280
VA_META_CNT       = 0x00435D2C  # +0x17D4 u32 2 -> 0 (disable IMX268 HDR metadata)

# Verified .text code/constant patch sites (ZERO relocations on these bytes!)
VA_GAIN_CONST_1   = 0x00402808  # f64 512.0 -> 256.0 (real_to_register_gain)
VA_GAIN_CAP_INSN  = 0x00402858  # Thumb-2 mov.w r3, #0x1c0 -> mov.w r3, #0xe0
VA_GAIN_CONST_2   = 0x00402904  # f64 512.0 -> 256.0 (calculate_exposure inverse)
VA_GPIO_IDX2_INSN = 0x0041A4E2  # Thumb movs r3, #2 (2302) -> movs r3, #1 (2301)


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
        self.relocs = self._parse_relocs()

    def va_to_off(self, va: int) -> int:
        rva = va - self.image_base
        for _, s_va, _, rptr, rsize in self.secs:
            if s_va <= rva < s_va + rsize:
                return rptr + (rva - s_va)
        raise ValueError(f"VA 0x{va:08X} not in raw PE sections")

    def _parse_relocs(self):
        rel_rva, rel_sz = struct.unpack_from("<II", self.buf, self.opt_off + 96 + 5 * 8)
        if not rel_rva or not rel_sz:
            return set()
        pos = self.va_to_off(self.image_base + rel_rva)
        end = pos + rel_sz
        out = set()
        while pos < end:
            page_rva, blk_sz = struct.unpack_from("<II", self.buf, pos)
            if blk_sz == 0:
                break
            for i in range((blk_sz - 8) // 2):
                ent = struct.unpack_from("<H", self.buf, pos + 8 + 2 * i)[0]
                if (ent >> 12) != 0:
                    va = self.image_base + page_rva + (ent & 0xFFF)
                    for b in range(4):
                        out.add(va + b)
            pos += blk_sz
        return out

    def patch_bytes(self, va: int, expected: bytes, replacement: bytes, allow_reloc: bool = False):
        assert len(expected) == len(replacement)
        off = self.va_to_off(va)
        actual = bytes(self.buf[off:off + len(expected)])
        if actual != expected:
            raise ValueError(
                f"Mismatch at VA 0x{va:08X}: expected {expected.hex()}, got {actual.hex()}"
            )
        if not allow_reloc:
            for i in range(len(replacement)):
                if (va + i) in self.relocs:
                    raise ValueError(f"Refusing to patch relocated byte at VA 0x{va + i:08X}")
        self.buf[off:off + len(replacement)] = replacement

    def write_bytes_unchecked(self, va: int, data: bytes, allow_reloc: bool = False):
        off = self.va_to_off(va)
        if not allow_reloc:
            for i in range(len(data)):
                if (va + i) in self.relocs:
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


def parse_op3_libmmcamera_imx179(elf_path: Path, res_idx: int = 0) -> dict:
    """
    Parse OP3's stock Android 9 `libmmcamera_imx179.so` inline `sensor_lib_t`.
    Locates `sensor_lib_t` by matching exact inline header:
      +0x000: "imx179\0"
      +0x020: slave_addr = 0x20
      +0x028: addr_type  = 2 (WORD)
      +0x030: id_reg = 0x0002, sensor_id = 0x0179, mask = 0x0FFF
    Then reads Qualcomm's inline `msm_camera_i2c_reg_setting_array` tables:
      init[0] @ +0x03DF8 (stride 0x4010, init_array.size @ +0x3BED8)
      res[i]  @ +0x3BEDC + i*0x4010 (res_array.size @ +0x73FBC)
      out[i]  @ +0x73FC0 + i*0x40
      csi     @ +0x74348 (u8 lane_cnt, u8 settle_cnt)
    """
    raw = elf_path.read_bytes()
    if raw[:4] != b"\x7fELF":
        raise ValueError(f"{elf_path} is not an ELF binary")

    id_pat = struct.pack("<HHH", 0x0002, 0x0179, 0x0FFF)
    base = None
    pos = 0
    while True:
        idx = raw.find(id_pat, pos)
        if idx == -1:
            break
        cand = idx - 0x30
        if cand >= 0 and raw[cand:cand + 7] == b"imx179\x00":
            slave = struct.unpack_from("<H", raw, cand + 0x20)[0]
            atype = struct.unpack_from("<I", raw, cand + 0x28)[0]
            if slave == 0x0020 and atype == 2:
                base = cand
                break
        pos = idx + 2

    if base is None:
        raise ValueError(f"Could not locate OP3 inline IMX179 sensor_lib_t in {elf_path}")

    def read_reg_arr(rel_off: int):
        arr = []
        for i in range(2048):
            r, v, d = struct.unpack_from("<HHI", raw, base + rel_off + 8 * i)
            if r == 0 and v == 0 and d == 0:
                break
            arr.append((r, v, d))
        return arr

    init_cnt = struct.unpack_from("<I", raw, base + 0x3BED8)[0]
    res_cnt = struct.unpack_from("<I", raw, base + 0x73FBC)[0]
    assert init_cnt >= 1, f"Unexpected init_cnt={init_cnt}"
    assert 0 <= res_idx < res_cnt, f"res_idx={res_idx} out of range (res_cnt={res_cnt})"

    init_regs = read_reg_arr(0x03DF8)
    res_regs = read_reg_arr(0x3BEDC + res_idx * 0x4010)

    oo = base + 0x73FC0 + res_idx * 0x40
    w, h, llp, fll, vt, op = struct.unpack_from("<HHHHII", raw, oo)
    min_fps = struct.unpack_from("<d", raw, oo + 0x18)[0]
    max_fps = struct.unpack_from("<d", raw, oo + 0x20)[0]

    lanes, settle = struct.unpack_from("<BB", raw, base + 0x74348)
    bayer = struct.unpack_from("<I", raw, base + 0x1D0)[0]
    vert_off = struct.unpack_from("<I", raw, base + 0x1EC)[0]
    act_w, act_h = struct.unpack_from("<II", raw, base + 0x23C)
    mask = 0x07 if lanes == 2 else 0x1F

    # Sanity-verify key extracted values against OP3 IMX179 datasheet/regs
    assert len(init_regs) >= 1 and len(res_regs) == 60, (
        f"Unexpected reg counts: init={len(init_regs)}, res={len(res_regs)}"
    )
    assert all(0x0001 <= r <= 0xFFFF and v <= 0xFF and d <= 500 for r, v, d in init_regs + res_regs)
    assert lanes == 4 and settle == 0x0B, f"Unexpected CSI params: lanes={lanes} settle=0x{settle:X}"
    assert bayer == 3, f"Unexpected bayer order {bayer} (expected 3=RGGB)"

    return {
        "source": elf_path.name,
        "source_sha256": hashlib.sha256(raw).hexdigest(),
        "slib_file_off": base,
        "res_idx": res_idx,
        "init_settings": init_regs,
        "res_settings": res_regs,
        "out_info": {
            "w": w, "h": h, "llp": llp, "fll": fll,
            "vt": vt, "op": op, "min_fps": min_fps, "max_fps": max_fps,
        },
        "csi_params": {"lanes": lanes, "settle": settle, "mask": mask, "assign": 0x4320},
        "active_array": {"w": act_w, "h": act_h},
        "vert_offset": vert_off,
        "bayer": bayer,
    }


def build_imx179_stream_sys(in_sys: Path, libmmcamera: Path, out_sys: Path, out_json: Path | None = None, res_idx: int = 0):
    raw = in_sys.read_bytes()
    in_sha = hashlib.sha256(raw).hexdigest()
    if in_sha != EXPECTED_RETAIL_SHA256:
        raise ValueError(f"Retail IMX268 SHA-256 mismatch: {in_sha} != {EXPECTED_RETAIL_SHA256}")

    cfg = parse_op3_libmmcamera_imx179(libmmcamera, res_idx=res_idx)
    init_regs = cfg["init_settings"]
    res_regs = cfg["res_settings"]
    oi = cfg["out_info"]
    csi = cfg["csi_params"]

    assert len(init_regs) <= MAX_INIT_SLOTS, f"init {len(init_regs)} > {MAX_INIT_SLOTS}"
    assert len(res_regs) <= MAX_RES_SLOTS, f"res {len(res_regs)} > {MAX_RES_SLOTS}"

    pe = PEImage(raw)

    # 1. Identity & bus parameters
    pe.patch_bytes(VA_SENSOR_NAME, b"imx268".ljust(32, b"\x00"), b"imx179".ljust(32, b"\x00"))
    pe.patch_bytes(VA_EEPROM_NAME, b"Sony_imx268_EEPROM".ljust(32, b"\x00"), b"\x00" * 32)
    pe.patch_bytes(VA_SLAVE_ADDR, struct.pack("<H", 0x0034), struct.pack("<H", 0x0020))
    pe.patch_bytes(VA_ID_REG, struct.pack("<HH", 0x0016, 0x0268), struct.pack("<HH", 0x0002, 0x0179))
    pe.patch_bytes(VA_MOUNT_ANGLE, struct.pack("<I", 360), struct.pack("<I", 270))
    pe.patch_bytes(VA_VERT_OFFSET, struct.pack("<I", 20), struct.pack("<I", cfg["vert_offset"]))
    pe.patch_bytes(
        VA_SENSOR_DIM_W,
        struct.pack("<II", 3872, 2178),
        struct.pack("<II", oi["w"], oi["h"]),
    )

    # 2. Factory register tables (zero relocated bytes touched!)
    init_blob = b"".join(struct.pack("<HHI", r, v, d) for r, v, d in init_regs)
    init_blob = init_blob.ljust(MAX_INIT_SLOTS * 8, b"\x00")
    res_blob = b"".join(struct.pack("<HHI", r, v, d) for r, v, d in res_regs)
    res_blob = res_blob.ljust(MAX_RES_SLOTS * 8, b"\x00")

    pe.write_bytes_unchecked(VA_INIT_BUF, init_blob)
    pe.write_bytes_unchecked(VA_RES_BUF, res_blob)
    pe.patch_bytes(VA_INIT_SIZE, struct.pack("<H", 77), struct.pack("<H", len(init_regs)))
    pe.patch_bytes(VA_RES_SIZE, struct.pack("<H", 76), struct.pack("<H", len(res_regs)))

    # 3. Exact factory out_info[0] + csi_params + disable IMX268 metadata
    pe.patch_bytes(
        VA_OUT_INFO_0,
        struct.pack("<HHHHII", 3872, 2178, 4200, 2372, 300000000, 300000000),
        struct.pack("<HHHHII", oi["w"], oi["h"], oi["llp"], oi["fll"], oi["vt"], oi["op"]),
    )
    pe.patch_bytes(VA_CSI_LANE_CNT, bytes([4, 9, 0x1F]), bytes([csi["lanes"], csi["settle"], csi["mask"]]))
    pe.patch_bytes(VA_CSI_CSID_CORE, bytes([2]), bytes([1]))  # OP3 CSID1!
    pe.patch_bytes(VA_CSI_LANE_ASGN, struct.pack("<H", 0x4320), struct.pack("<H", csi["assign"]))
    pe.patch_bytes(VA_META_W0, struct.pack("<I", 3872), struct.pack("<I", oi["w"]))
    pe.patch_bytes(VA_META_W1, struct.pack("<I", 3872), struct.pack("<I", oi["w"]))
    pe.patch_bytes(VA_META_CNT, struct.pack("<I", 2), struct.pack("<I", 0))

    # 4. .text patches: Sony IMX179 gain law (256.0, cap 0xE0) + CAMP GPIO index 2 -> 1 (GPIO 23)
    pe.patch_bytes(VA_GAIN_CONST_1, struct.pack("<d", 512.0), struct.pack("<d", 256.0))
    pe.patch_bytes(VA_GAIN_CONST_2, struct.pack("<d", 512.0), struct.pack("<d", 256.0))
    pe.patch_bytes(VA_GAIN_CAP_INSN, bytes.fromhex("4ff4e073"), bytes.fromhex("4ff0e003"))
    pe.patch_bytes(VA_GPIO_IDX2_INSN, bytes.fromhex("0223"), bytes.fromhex("0123"))

    # 5. Strip Authenticode & recompute PE CheckSum
    checksum = pe.strip_authenticode_and_rechecksum()

    out_sys.parent.mkdir(parents=True, exist_ok=True)
    out_sys.write_bytes(pe.buf)
    out_sha = hashlib.sha256(pe.buf).hexdigest()

    if out_json is not None:
        export = dict(cfg)
        export["init_settings"] = [[f"0x{r:04X}", f"0x{v:02X}", d] for r, v, d in init_regs]
        export["res_settings"] = [[f"0x{r:04X}", f"0x{v:02X}", d] for r, v, d in res_regs]
        export["output_sys"] = out_sys.name
        export["output_sha256"] = out_sha
        export["pe_checksum"] = f"0x{checksum:08X}"
        out_json.write_text(json.dumps(export, indent=2) + "\n", encoding="utf-8")

    print(f"OK: built {out_sys} ({len(pe.buf)} B)")
    print(f"  Source ELF : {libmmcamera.name} (sha256={cfg['source_sha256'][:16]}...)")
    print(f"  Tables     : init={len(init_regs)} regs, res[{res_idx}]={len(res_regs)} factory regs (0 relocs touched)")
    print(f"  Mode       : {oi['w']}x{oi['h']} llp={oi['llp']} fll={oi['fll']} vt=op={oi['vt']} Hz")
    print(f"  CSI-2      : {csi['lanes']}-lane settle=0x{csi['settle']:02X} ({csi['settle']}) mask=0x{csi['mask']:02X} csid=1")
    print(f"  PE CheckSum: 0x{checksum:08X}")
    print(f"  SHA-256    : {out_sha}")


def main():
    ap = argparse.ArgumentParser(description="Build Stage-2B factory pixel-streaming OP3 IMX179 driver")
    ap.add_argument("--in-sys", type=Path, required=True)
    ap.add_argument("--from-libmmcamera", type=Path, required=True)
    ap.add_argument("--out-sys", type=Path, required=True)
    ap.add_argument("--out-json", type=Path, default=None)
    ap.add_argument("--res-idx", type=int, default=0)
    args = ap.parse_args()
    build_imx179_stream_sys(args.in_sys, args.from_libmmcamera, args.out_sys, args.out_json, args.res_idx)


if __name__ == "__main__":
    main()
