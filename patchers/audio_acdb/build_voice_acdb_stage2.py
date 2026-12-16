#!/usr/bin/env python3
"""
build_voice_acdb_stage2.py — Surgical Voice Call CVD/VPM ACDB fix for OnePlus 3
Cellular Stage-2 (built strictly on top of mic_prep's live-proven ACDBs).

Root Cause (proven in qcadcm8996.sys machine code):
  - qcadcm8996.sys!0x449308 (acdb_ioctl 0x0001122D -> DPROPLUT pid 0x000113AD)
    returns the ADM Audio COPP topology (0x00010315 DEFAULT_MIC_COPP_TOPOLOGY).
  - qcadcm8996.sys!0x469118 (acdb_ioctl 0x00011292 -> DPROPLUT pid 0x000113AF),
    called from 0x46f54e (tx_dev) & 0x46f560 (rx_dev), returns the CVD VocProc
    CELLULAR VOICE CALL topology passed into VSS_IVOCPROC_CMD_CREATE_FULL_CONTROL_SESSION_V3.
  - mic_prep fixed ADM capture (0x000113AD -> 0x00010315) across all 8 TX mic
    devices, but also overwrote 0x000113AF (CVD Voice TX topology) to 0x00010315
    (an ADM topology, NOT a VPM voice topology!), which causes ADSP CVD/VPM to
    reject cellular voice audio sessions on Handset, Speakerphone, and 3.5mm Headset!

Fix (strictly 4 bytes modified in-place per ACDB, zero structural shift):
  - Keeps 0x000113AD == 0x00010315 (100% of mic_prep's 36/36 recording fixes intact!).
  - Restores 0x000113AF -> 0x00010F71 (VPM_TX_SM_ECNS, universal 1-mic Voice ECNS,
    present 6x in OP3 qcadsp8996.op3.mbn sm_ecns_1.so.1, matching stock HP Dev 8/16/33/34)
    on all 8 mono TX mic devices:
      1. Handset_cal_8996.acdb: Dev 4, Dev 6      (Dev 7 earpiece 0x00010F77 intact)
      2. Speaker_cal_8996.acdb: Dev 11, 501, 502, 503, 601 (Dev 15 TFA9890 0x1006 / 0x00010F77 intact)
      3. Headset_cal_8996.acdb: Dev 8             (Dev 9, 10 RX 0x00010F77 intact)
  - Codec_cal_8996.acdb (91a2661c...) and Bluetooth_cal_8996.acdb (Dev 77=0x10F73,
    Dev 78=0x10F77) require zero changes.
"""
import hashlib
import struct
from pathlib import Path

MIC_PREP = Path(__import__("os").environ.get("OP3_MIC_PREP_DIR", str(Path(__file__).resolve().parent)))
OUT_DIR = Path(__file__).resolve().parent

ADM_DEFAULT_MIC = 0x00010315
VPM_TX_SM_ECNS = 0x00010F71
VPM_RX_DEFAULT = 0x00010F77

SPECS = [
    (
        "Handset_cal_8996.acdb",
        "88bf7a161aa5d58893507a0041c8e2aece888c1e9ac7f2babc9c627cefcbf498",
        [4, 6],
        {7: VPM_RX_DEFAULT, 107: VPM_RX_DEFAULT},
    ),
    (
        "Speaker_cal_8996.acdb",
        "a3220529b2673fc3691be12e874abc55be82330f5cd2c6522a27a42a8258056d",
        [11, 501, 502, 503, 601],
        {15: VPM_RX_DEFAULT},
    ),
    (
        "Headset_cal_8996.acdb",
        "1900f9da103681fb7af2d1855ff8d1da0076118686b40ddedcf53a1723485192",
        [8],
        {9: VPM_RX_DEFAULT, 10: VPM_RX_DEFAULT, 16: VPM_TX_SM_ECNS, 17: VPM_RX_DEFAULT},
    ),
]


def parse_dproplut(blob: bytes):
    lut = blob.index(b"DPROPLUT")
    pool_hdr = blob.index(b"DATAPOOL")
    pool = pool_hdr + 12
    cnt = struct.unpack_from("<I", blob, lut + 12)[0]
    entries = {}
    for pos in range(lut + 16, lut + 16 + 12 * cnt, 12):
        dev, pid, doff = struct.unpack_from("<III", blob, pos)
        entries[(dev, pid)] = doff
    return entries, pool


def patch_one(name: str, expected_in_sha: str, tx_devs: list[int], rx_checks: dict[int, int]) -> Path:
    src = MIC_PREP / name
    orig = src.read_bytes()
    got_sha = hashlib.sha256(orig).hexdigest()
    assert got_sha == expected_in_sha, f"{name} input SHA mismatch: got {got_sha}, expected {expected_in_sha}"

    entries, pool = parse_dproplut(orig)
    buf = bytearray(orig)

    # Confirm all target TX devices share the single appended 0x113AF slot (and no other device uses it!)
    target_doffs = {entries[(d, 0x000113AF)] for d in tx_devs}
    assert len(target_doffs) == 1, f"{name}: expected 1 shared 0x113AF DATAPOOL slot, got {target_doffs}"
    doff = next(iter(target_doffs))

    # Ensure NO non-target (dev, pid) aliases this exact DATAPOOL offset
    for (dev, pid), off in entries.items():
        if off == doff:
            assert pid == 0x000113AF and dev in tx_devs, (
                f"{name}: unexpected alias ({dev}, 0x{pid:x}) at DATAPOOL+0x{doff:x}"
            )

    plen, old_val = struct.unpack_from("<II", buf, pool + doff)
    assert plen == 4, f"{name}: unexpected 0x113AF payload len {plen}"
    assert old_val == ADM_DEFAULT_MIC, f"{name}: expected 0x{ADM_DEFAULT_MIC:08X}, got 0x{old_val:08X}"

    val_file_off = pool + doff + 4
    struct.pack_into("<I", buf, val_file_off, VPM_TX_SM_ECNS)

    # Verify strictly 4 bytes (actually <=4 non-equal bytes) changed inside val_file_off..val_file_off+4
    diff_idx = [i for i in range(len(orig)) if orig[i] != buf[i]]
    assert diff_idx and all(val_file_off <= i < val_file_off + 4 for i in diff_idx), (
        f"{name}: unexpected diff offsets {diff_idx}"
    )

    out_path = OUT_DIR / name
    out_path.write_bytes(bytes(buf))
    verify_one(out_path, tx_devs, rx_checks)
    out_sha = hashlib.sha256(bytes(buf)).hexdigest()
    print(f"  OK {name:24s} ({len(buf):6d} B) @ file+0x{val_file_off:06X}: 0x{old_val:08X} -> 0x{VPM_TX_SM_ECNS:08X}  sha256={out_sha}")
    return out_path


def verify_one(path: Path, tx_devs: list[int], rx_checks: dict[int, int]) -> None:
    blob = path.read_bytes()
    assert blob[:8] == b"QCMSNDDB" and blob[0x10:0x14] == b"AVDB"
    hdr_sz1, hdr_sz2 = struct.unpack_from("<II", blob, 0x18)
    assert hdr_sz1 == len(blob) - 0x20 and hdr_sz2 == len(blob) - 0x20
    entries, pool = parse_dproplut(blob)

    for d in tx_devs:
        # 0x113AF must be VPM_TX_SM_ECNS (0x00010F71)
        off_af = entries[(d, 0x000113AF)]
        plen, val_af = struct.unpack_from("<II", blob, pool + off_af)
        assert plen == 4 and val_af == VPM_TX_SM_ECNS, f"{path.name} Dev {d} 0x113AF=0x{val_af:08X}"
        # 0x113AD must STILL be all 0x00010315 (preserving mic_prep ADM recording fixes!)
        off_ad = entries[(d, 0x000113AD)]
        plen_ad = struct.unpack_from("<I", blob, pool + off_ad)[0]
        words_ad = struct.unpack_from(f"<{plen_ad // 4}I", blob, pool + off_ad + 4)
        assert plen_ad == 56 and all(words_ad[i] == ADM_DEFAULT_MIC for i in range(1, len(words_ad), 2)), (
            f"{path.name} Dev {d} 0x113AD regressed: {words_ad}"
        )
        # 0x113B7 channels must still be 1 (mono)
        off_b7 = entries[(d, 0x000113B7)]
        plen_b7 = struct.unpack_from("<I", blob, pool + off_b7)[0]
        w_b7 = struct.unpack_from(f"<{plen_b7 // 4}I", blob, pool + off_b7 + 4)
        assert w_b7[3] == 1, f"{path.name} Dev {d} 0x113B7 channels != 1: {w_b7}"

    for rx_dev, exp_topo in rx_checks.items():
        off_af = entries[(rx_dev, 0x000113AF)]
        plen, val_af = struct.unpack_from("<II", blob, pool + off_af)
        assert plen == 4 and val_af == exp_topo, f"{path.name} Dev {rx_dev} 0x113AF=0x{val_af:08X} != 0x{exp_topo:08X}"

    # Speaker_cal extra guard: Dev 15 TFA9890 QUATERNARY_MI2S_RX (0x1006) mono intact!
    if path.name == "Speaker_cal_8996.acdb":
        off_b6 = entries[(15, 0x000113B6)]
        off_b7 = entries[(15, 0x000113B7)]
        w_b6 = struct.unpack_from("<2I", blob, pool + off_b6 + 4)
        w_b7 = struct.unpack_from("<12I", blob, pool + off_b7 + 4)
        assert w_b6 == (0x000112A7, 0x00012A50) and w_b7[2] == 0x1006 and w_b7[7] == 1, (
            f"Speaker Dev 15 MI2S regressed: b6={w_b6}, b7={w_b7}"
        )


def main():
    print("=== Building Stage-2 Voice Call CVD/VPM ACDB Fixes ===")
    for name, exp_sha, tx_devs, rx_checks in SPECS:
        patch_one(name, exp_sha, tx_devs, rx_checks)
    print("ALL 3 VOICE ACDBs BUILT & VERIFIED OK")


if __name__ == "__main__":
    main()
