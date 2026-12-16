#!/usr/bin/env python3
"""Build all OnePlus 3 Microphone / Audio Capture fix artifacts in mic_prep/.

Produces:
  1. Codec_cal_8996.acdb
     - Fixes ADC_4 (0x00020103, OP3 Primary Bottom Mic AMIC4):
       MICBIAS2/CFILT2 (2,2) -> MICBIAS1/CFILT1 (1,1) @ 1800 mV (0x708), ADC4 gain 13->14 (0x0E)
       (matching op3_dtb00.dts L4537/L8491 "AMIC4"<-"MIC BIAS1"<-"Primary Mic" & mixer_paths_tasha.xml).
     - Fixes ADC_2 (0x00020101, OP3 3.5mm Headset Mic AMIC2):
       MICBIAS2 voltage 1800 mV (0x708) -> 2700 mV (0xA8C), ADC2 gain 13->18 (0x12)
       (matching op3_dtb00.dts L4538/L8491 qcom,cdc-micbias2-mv=<0xa8c> & mixer_paths_tasha.xml).
     - Fixes ADC_5 (0x00020104, OP3 Secondary Top Noise Mic AMIC5):
       Keeps MICBIAS3/CFILT3 (3,3) @ 1800 mV (0x708), updates ADC5 gain 13->14 (0x0E).
  2. Speaker_cal_8996.acdb
     - Starts from Run 87's hardware-verified bottom loudspeaker Speaker_cal_8996.acdb
       (SHA-256 fd3d401246abc4c062605b5b9ace2b1a23b19c92f3815f3ac6fb72dd6d57dbe7),
       preserving DeviceID=15 (QUATERNARY_MI2S_RX 0x1006 mono ADM route) 100% byte-for-byte intact!
     - Patches TX capture devices 601 (TopologyMicIn Device0), 502 (TopologyMicIn Device1),
       11 (TopologyMicArray1 Device0), 503 (TopologyMicArray1 Device1), and 501 (TopologyHandsetMic Device1):
       * ulCodecPathId -> 0x00020103 (ADC_4 Primary Bottom Mic), channels -> 1
       * 0x00012A4B -> [3, 0, 0, 0, 0, 0, 0, 0] (PCM_CHANNEL_C; also fixes broken [0]*8 on Dev 502 & 503)
       * 0x000113AD -> all 7 app types mapped to 0x00010315 (DEFAULT_MIC_COPP_TOPOLOGY, eliminating
         ADSP apr_status=1 rejections on 0x00010F87 / 0x00010F73)
       * 0x000113AF -> [0x00010315]
  3. Handset_cal_8996.acdb
     - Starts from stock HP Handset_cal_8996.acdb (SHA-256 95135f7d...), preserving RX Dev 7 earpiece 100% intact.
     - Patches TX capture devices 6 (TopologyHandsetMic Device0) and 4 (HANDSET_MIC):
       * ulCodecPathId -> 0x00020103 (ADC_4 Primary Bottom Mic), channels -> 1, AFE 0x4001 SLIMBUS_0_TX, shared_ch 0x93
       * 0x00012A4B -> [3, 0, 0, 0, 0, 0, 0, 0] (PCM_CHANNEL_C)
       * 0x000113AD -> all 7 app types mapped to 0x00010315 (eliminating 24x ADSP rejections on 0x00010F74)
       * 0x000113AF -> [0x00010315]
  4. Headset_cal_8996.acdb
     - Starts from stock HP Headset_cal_8996.acdb (SHA-256 c618e2c5...), preserving RX Dev 9 & 10 100% intact.
     - Patches TX capture device 8 (TopologyMicHeadset Device0, already ulCodecPathId=0x00020101 ADC_2):
       * 0x000113AD -> all 7 app types mapped to 0x00010315 (eliminating 0x00010F73 rejection)
       * 0x000113AF -> [0x00010315]
  5. SYSTEM.mic_patched
     - Built via patch_system_mic.py against the latest Run 108 SYSTEM.replayed hive on disk.
"""
import hashlib
import json
from pathlib import Path
import struct

from patch_system_mic import patch_system_mic_hive

ROOT = Path(__import__("os").environ.get("OP3_WORK_DIR", str(Path(__file__).resolve().parent)))
OUT_DIR = ROOT / r"tmp_live_artifacts\op3_platform_20261213\mic_prep"
HP_STOCK = OUT_DIR / "hp_acdb_stock"
RUN87_SPK = ROOT / r"tmp_live_artifacts\op3_audio_20261212\run81_prep\Speaker_cal_8996.acdb"
RUN108_SYS = ROOT / r"tmp_live_artifacts\op3_platform_20261213\run108_smooth_touch\SYSTEM.replayed"

STOCK_CODEC_SHA256 = "f74e7709894a11cae0d46bcac2e8347bc136463978337cb73bcbd10a9a792dd7"
RUN87_SPEAKER_SHA256 = "fd3d401246abc4c062605b5b9ace2b1a23b19c92f3815f3ac6fb72dd6d57dbe7"
STOCK_HANDSET_SHA256 = "95135f7d92eded9cbe8b4c6b6921ed7f0ed8503158ca7aeddfc2993528949578"
STOCK_HEADSET_SHA256 = "c618e2c5e1f766d2435f28312e79dbf375f2b8c5d8180849f1678828a453d0d9"

DEFAULT_MIC_COPP_TOPO = 0x00010315
ADC_4_PATH_ID = 0x00020103
ADC_2_PATH_ID = 0x00020101
ADC_5_PATH_ID = 0x00020104

ALL_TX_APP_TOPO_0x10315 = (
    0x00011135, DEFAULT_MIC_COPP_TOPO,
    0x00011137, DEFAULT_MIC_COPP_TOPO,
    0x00011139, DEFAULT_MIC_COPP_TOPO,
    0x0001113B, DEFAULT_MIC_COPP_TOPO,
    0x0001113D, DEFAULT_MIC_COPP_TOPO,
    0x0001113F, DEFAULT_MIC_COPP_TOPO,
    0x00011143, DEFAULT_MIC_COPP_TOPO,
)


def build_patched_codec_cal(stock_bytes: bytes) -> bytes:
    if hashlib.sha256(stock_bytes).hexdigest() != STOCK_CODEC_SHA256:
        raise ValueError("Input Codec_cal_8996.acdb SHA-256 mismatch")

    data = bytearray(stock_bytes)
    lut = stock_bytes.index(b"CDCLUT0")
    clen, cnt = struct.unpack_from("<II", stock_bytes, lut + 8)
    stride = (clen - 4) // cnt
    if stride != 12:
        raise ValueError(f"Unexpected CDCLUT0 stride: {stride}")

    pool_hdr = stock_bytes.index(b"DATAPOOL")
    pool = pool_hdr + 12

    lut_entry_off = {}
    orig_words = {}
    for i in range(cnt):
        pos = lut + 16 + i * 12
        path_id, pid, doff = struct.unpack_from("<III", stock_bytes, pos)
        lut_entry_off[(path_id, pid)] = pos + 8
        plen = struct.unpack_from("<I", stock_bytes, pool + doff)[0]
        if plen % 4 != 0:
            raise ValueError(f"Non-u32 CDCLUT0 payload len {plen} for 0x{path_id:08x}")
        orig_words[(path_id, pid)] = list(struct.unpack_from(f"<{plen // 4}I", stock_bytes, pool + doff + 4))

    def append_cdc_path(path_id: int, words: list[int]):
        key = (path_id, 0x0001319E)
        new_rel_off = len(data) - pool
        struct.pack_into("<I", data, lut_entry_off[key], new_rel_off)
        data.extend(struct.pack(f"<I{len(words)}I", 4 * len(words), *words))

    def patch_action_pairs(words: list[int], replacements: dict[int, int]) -> list[int]:
        if words[0] != 0x78:
            raise ValueError(f"Unexpected CDCLUT0 header size: 0x{words[0]:x}")
        out = list(words)
        # Action (opcode, arg) pairs start at u32[30] (+0x78)
        hits = {op: 0 for op in replacements}
        for idx in range(30, len(out), 2):
            op = out[idx]
            if op in replacements:
                out[idx + 1] = replacements[op]
                hits[op] += 1
        for op, c in hits.items():
            if c == 0:
                raise ValueError(f"Opcode 0x{op:08x} not found in CDCLUT0 path 0x{words[2]:08x}")
        return out

    # 1. Patch ADC_4 (0x00020103): Primary Bottom Mic AMIC4 -> MIC BIAS1 (1), CFILT1 (1), 1800 mV (0x708), gain=14 (0x0E)
    w_adc4 = orig_words[(ADC_4_PATH_ID, 0x0001319E)]
    if w_adc4[6] != 0x00010004:
        raise ValueError(f"Unexpected ADC_4 input id: 0x{w_adc4[6]:08x}")
    w_adc4_patched = patch_action_pairs(
        w_adc4,
        {
            0x100D0001: 1,       # MIC BIAS1 (enable & disable)
            0x100D0002: 1,       # CFILT1    (enable & disable)
            0x100D0005: 0x0708,  # 1800 mV
            0x10070009: 0x000E,  # ADC4 Volume = 14
        },
    )
    append_cdc_path(ADC_4_PATH_ID, w_adc4_patched)

    # 2. Patch ADC_2 (0x00020101): 3.5mm Headset Mic AMIC2 -> MIC BIAS2 (2), CFILT2 (2), 2700 mV (0xA8C), gain=18 (0x12)
    w_adc2 = orig_words[(ADC_2_PATH_ID, 0x0001319E)]
    if w_adc2[6] != 0x00010002:
        raise ValueError(f"Unexpected ADC_2 input id: 0x{w_adc2[6]:08x}")
    w_adc2_patched = patch_action_pairs(
        w_adc2,
        {
            0x100D0001: 2,       # MIC BIAS2
            0x100D0002: 2,       # CFILT2
            0x100D0005: 0x0A8C,  # 2700 mV (op3_dtb00.dts qcom,cdc-micbias2-mv = <0xa8c>)
            0x10070009: 0x0012,  # ADC2 Volume = 18
        },
    )
    append_cdc_path(ADC_2_PATH_ID, w_adc2_patched)

    # 3. Patch ADC_5 (0x00020104): Secondary Top Noise Mic AMIC5 -> MIC BIAS3 (3), CFILT3 (3), 1800 mV (0x708), gain=14 (0x0E)
    w_adc5 = orig_words[(ADC_5_PATH_ID, 0x0001319E)]
    if w_adc5[6] != 0x00010005:
        raise ValueError(f"Unexpected ADC_5 input id: 0x{w_adc5[6]:08x}")
    w_adc5_patched = patch_action_pairs(
        w_adc5,
        {
            0x10070009: 0x000E,  # ADC5 Volume = 14
        },
    )
    append_cdc_path(ADC_5_PATH_ID, w_adc5_patched)

    # Update DATAPOOL chunk size and ACDB header payload sizes (+0x18, +0x1c)
    struct.pack_into("<I", data, pool_hdr + 8, len(data) - pool)
    struct.pack_into("<II", data, 0x18, len(data) - 0x20, len(data) - 0x20)
    return bytes(data)


class DpropPatcher:
    def __init__(self, base_bytes: bytes, expected_sha256: str):
        if hashlib.sha256(base_bytes).hexdigest() != expected_sha256:
            raise ValueError(f"Base ACDB SHA-256 mismatch: expected {expected_sha256}")
        self.base = base_bytes
        self.data = bytearray(base_bytes)
        self.lut = base_bytes.index(b"DPROPLUT")
        self.pool_hdr = base_bytes.index(b"DATAPOOL")
        self.pool = self.pool_hdr + 12
        self.count = struct.unpack_from("<I", base_bytes, self.lut + 12)[0]
        self.lut_off_field = {}
        for pos in range(self.lut + 16, self.lut + 16 + 12 * self.count, 12):
            dev, pid = struct.unpack_from("<II", base_bytes, pos)
            self.lut_off_field[(dev, pid)] = pos + 8

    def append_prop(self, dev_id: int, pid: int, *words: int) -> int:
        rel_off = len(self.data) - self.pool
        struct.pack_into("<I", self.data, self.lut_off_field[(dev_id, pid)], rel_off)
        self.data.extend(struct.pack(f"<I{len(words)}I", 4 * len(words), *words))
        return rel_off

    def point_prop(self, dev_id: int, pid: int, rel_off: int):
        struct.pack_into("<I", self.data, self.lut_off_field[(dev_id, pid)], rel_off)

    def get_prop_off_and_words(self, dev_id: int, pid: int) -> tuple[int, tuple[int, ...]]:
        rel_off = struct.unpack_from("<I", self.data, self.lut_off_field[(dev_id, pid)])[0]
        plen = struct.unpack_from("<I", self.data, self.pool + rel_off)[0]
        words = struct.unpack_from(f"<{plen // 4}I", self.data, self.pool + rel_off + 4)
        return rel_off, words

    def finalize(self) -> bytes:
        struct.pack_into("<I", self.data, self.pool_hdr + 8, len(self.data) - self.pool)
        struct.pack_into("<II", self.data, 0x18, len(self.data) - 0x20, len(self.data) - 0x20)
        return bytes(self.data)


def build_patched_speaker_cal(run87_spk_bytes: bytes) -> bytes:
    p = DpropPatcher(run87_spk_bytes, RUN87_SPEAKER_SHA256)

    # Verify Run 87 mono speaker Dev 15 is present before patching TX mics
    _, dev15_b6 = p.get_prop_off_and_words(15, 0x000113B6)
    _, dev15_b7 = p.get_prop_off_and_words(15, 0x000113B7)
    mono_map_off, dev15_map = p.get_prop_off_and_words(15, 0x00012A4B)
    if dev15_b6 != (0x000112A7, 0x00012A50) or dev15_b7[2] != 0x1006 or dev15_b7[7] != 1 or dev15_map != (3, 0, 0, 0, 0, 0, 0, 0):
        raise ValueError("Run 87 Dev 15 MI2S mono speaker config check failed!")

    # Append one shared 0x113AD (all 0x10315) and one shared 0x113AF ([0x10315]) record,
    # and two SLIMbus_3_TX (0x4007) mono ADC_4 (0x00020103) 0x113B7 records:
    #   - shared_ch = 0x8f for Device0 endpoints (Dev 601, Dev 11)
    #   - shared_ch = 0x8c for Device1 endpoints (Dev 501, Dev 502, Dev 503)
    b7_8f_off = p.append_prop(601, 0x000113B7, 1, ADC_4_PATH_ID, 1, 1, 0x100, 2, 0x4007, 0, 0, 0x0000008F, 0)
    b7_8c_off = p.append_prop(502, 0x000113B7, 1, ADC_4_PATH_ID, 1, 1, 0x100, 2, 0x4007, 0, 0, 0x0000008C, 0)
    ad_off = p.append_prop(601, 0x000113AD, *ALL_TX_APP_TOPO_0x10315)
    af_off = p.append_prop(601, 0x000113AF, DEFAULT_MIC_COPP_TOPO)

    for dev_d0 in (601, 11):
        p.point_prop(dev_d0, 0x000113B7, b7_8f_off)
        p.point_prop(dev_d0, 0x00012A4B, mono_map_off)
        p.point_prop(dev_d0, 0x000113AD, ad_off)
        p.point_prop(dev_d0, 0x000113AF, af_off)

    for dev_d1 in (501, 502, 503):
        p.point_prop(dev_d1, 0x000113B7, b7_8c_off)
        p.point_prop(dev_d1, 0x00012A4B, mono_map_off)
        p.point_prop(dev_d1, 0x000113AD, ad_off)
        p.point_prop(dev_d1, 0x000113AF, af_off)

    return p.finalize()


def build_patched_handset_cal(stock_handset_bytes: bytes) -> bytes:
    p = DpropPatcher(stock_handset_bytes, STOCK_HANDSET_SHA256)

    mono_map_off, dev4_map = p.get_prop_off_and_words(4, 0x00012A4B)
    if dev4_map != (3, 0, 0, 0, 0, 0, 0, 0):
        raise ValueError(f"Unexpected Dev 4 0x12A4B map in Handset_cal: {dev4_map}")

    # SLIMBUS_0_TX (0x4001), shared_ch = 0x93, mono ADC_4 (0x00020103)
    b7_93_off = p.append_prop(6, 0x000113B7, 1, ADC_4_PATH_ID, 1, 1, 0x100, 2, 0x4001, 0, 0, 0x00000093, 0)
    ad_off = p.append_prop(6, 0x000113AD, *ALL_TX_APP_TOPO_0x10315)
    af_off = p.append_prop(6, 0x000113AF, DEFAULT_MIC_COPP_TOPO)

    for did in (6, 4):
        p.point_prop(did, 0x000113B7, b7_93_off)
        p.point_prop(did, 0x00012A4B, mono_map_off)
        p.point_prop(did, 0x000113AD, ad_off)
        p.point_prop(did, 0x000113AF, af_off)

    return p.finalize()


def build_patched_headset_cal(stock_headset_bytes: bytes) -> bytes:
    p = DpropPatcher(stock_headset_bytes, STOCK_HEADSET_SHA256)

    # Verify Dev 8 already uses ADC_2 (0x00020101), ch=1, SLIMBUS_1_TX (0x4003), shared_ch=0x8c, map=[3,0..0]
    _, dev8_b7 = p.get_prop_off_and_words(8, 0x000113B7)
    _, dev8_map = p.get_prop_off_and_words(8, 0x00012A4B)
    if dev8_b7[1] != ADC_2_PATH_ID or dev8_b7[3] != 1 or dev8_map != (3, 0, 0, 0, 0, 0, 0, 0):
        raise ValueError(f"Unexpected Dev 8 config in Headset_cal: b7={dev8_b7} map={dev8_map}")

    p.append_prop(8, 0x000113AD, *ALL_TX_APP_TOPO_0x10315)
    p.append_prop(8, 0x000113AF, DEFAULT_MIC_COPP_TOPO)
    return p.finalize()


def main():
    codec_out = OUT_DIR / "Codec_cal_8996.acdb"
    spk_out = OUT_DIR / "Speaker_cal_8996.acdb"
    handset_out = OUT_DIR / "Handset_cal_8996.acdb"
    headset_out = OUT_DIR / "Headset_cal_8996.acdb"
    sys_out = OUT_DIR / "SYSTEM.mic_patched"

    codec_bytes = build_patched_codec_cal((HP_STOCK / "Codec_cal_8996.acdb").read_bytes())
    codec_out.write_bytes(codec_bytes)

    spk_bytes = build_patched_speaker_cal(RUN87_SPK.read_bytes())
    spk_out.write_bytes(spk_bytes)

    handset_bytes = build_patched_handset_cal((HP_STOCK / "Handset_cal_8996.acdb").read_bytes())
    handset_out.write_bytes(handset_bytes)

    headset_bytes = build_patched_headset_cal((HP_STOCK / "Headset_cal_8996.acdb").read_bytes())
    headset_out.write_bytes(headset_bytes)

    sys_res = patch_system_mic_hive(RUN108_SYS, sys_out, deterministic_ts=True)

    summary = {}
    for p in (codec_out, spk_out, handset_out, headset_out, sys_out):
        b = p.read_bytes()
        summary[p.name] = {"size_bytes": len(b), "sha256": hashlib.sha256(b).hexdigest()}
    summary["system_patch_details"] = sys_res

    (OUT_DIR / "build_summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")

    print("=== Built OnePlus 3 Microphone Fix Artifacts ===")
    for name in ("Codec_cal_8996.acdb", "Speaker_cal_8996.acdb", "Handset_cal_8996.acdb", "Headset_cal_8996.acdb", "SYSTEM.mic_patched"):
        info = summary[name]
        print(f"  {name:<26} {info['size_bytes']:>10} B  sha256={info['sha256']}")


if __name__ == "__main__":
    main()
