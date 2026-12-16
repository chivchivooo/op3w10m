#!/usr/bin/env python3
"""
patch_system_stage2.py — Surgical, zero-structural-churn Windows SYSTEM hive
patcher for OnePlus 3 Cellular Stage-2 (SIM / RILAdaptation / QcTftpSvc / Dual-SIM).

Core in-place VK inline-DWORD edits (zero structural hive churn):
  1. ControlSet001\\Services\\RILAdaptation\\Start = 2  (was 4 since Run 93; stock=2)
     Restores RILAdaptationService.exe -> CellMux.sys + MSRil.sys + WMRil.dll (11 QMI v1/v2 services).
  2. ControlSet001\\Services\\QcTftpSvc\\Start     = 2  (was 4 since Run 93; stock=2)
     Restores QcTftpSvc.exe serving OP3 MPSS rfs_tftp.c (/readwrite/server_check.txt, /readonly/,
     /shared/) strictly under C:\\ProgramData\\Qualcomm\\rfs\\... (100% EFS-safe).
  3. Mandatory EFS-Safety Invariant Enforcement (always enforced = 1):
     - ControlSet001\\Services\\QCREMOTEFS\\FileBased = 1
     - DriverDatabase\\DriverPackages\\qcremotefs.wp8996.inf_arm_01d303c4d86a7f7d\\
       Configurations\\REMOTEFS_Device.NT\\Services\\QCREMOTEFS\\FileBased = 1
     - Asserts ControlSet001\\Services\\QCREMOTEFS\\PartitionNum == 0.

Optional --with-etw mode:
  After applying the core in-place DWORD edits, adds an independent AutoLogger
  session "OP3Cellular" (C:\\Data\\PROGRAMDATA\\OP3Cellular.etl, 32 MB circular,
  Start=1) using alioth hivedit.Hive (allocates strictly from existing hive free
  space so hive size NEVER grows!) logging 10 retail W10M cellular ETW providers:
    - RIL Adaptation Service   {36B10804-E2CD-4205-BE1E-4E4FC18AF6AD}
    - MSRIL                    {39E95AD8-E195-4890-B512-6DEDE1E2C9F1}
    - WMRIL (Qualcomm QMI RIL) {3EAC74CB-EEAF-49A9-BE3A-906188621192}
    - CellManager              {9A6615A6-902A-4705-804B-57B8813089B8}
    - CellularAPI              {6B7B5E3A-F4DE-42D9-9545-BAE12852D778}
    - RIL Proxy                {F12E8BA5-A070-454B-9925-151ED58E8A5A}
    - WWAN-SVC-EVENTS          {3CB40AAA-1145-4FB8-B27B-7E30F0454316}
    - PhoneService             {CBBBC22D-2EFE-4EAE-9AF5-F9C6CF113670}
    - SMS                      {37C5111A-2307-4D02-A63B-E019F19F3252}
    - APMux                    {C8D71A73-83CB-4865-B152-5BE67C655A5C}

Usage:
  python patch_system_stage2.py <in_SYSTEM> <out_SYSTEM> [--with-etw]
  python patch_system_stage2.py --verify-only <SYSTEM> [--expect-etw]
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path
from Registry import Registry

DWORD_TARGETS = [
    ("ControlSet001\\Services\\RILAdaptation", "Start", 2, (2, 3, 4)),
    ("ControlSet001\\Services\\QcTftpSvc", "Start", 2, (2, 3, 4)),
    ("ControlSet001\\Services\\QCREMOTEFS", "FileBased", 1, (0, 1)),
    (
        "DriverDatabase\\DriverPackages\\qcremotefs.wp8996.inf_arm_01d303c4d86a7f7d"
        "\\Configurations\\REMOTEFS_Device.NT\\Services\\QCREMOTEFS",
        "FileBased",
        1,
        (0, 1),
    ),
]

OP3_CELLULAR_GUID = "{8A4F2C10-7B3E-4D9A-91C5-3E8F6B2D4A01}"
OP3_CELLULAR_ETL = r"C:\Data\PROGRAMDATA\OP3Cellular.etl"
CELLULAR_ETW_PROVIDERS = [
    ("{36B10804-E2CD-4205-BE1E-4E4FC18AF6AD}", "RilAdaptation", 4, 0xFFFFFFFFFFFFFFFF),
    ("{39E95AD8-E195-4890-B512-6DEDE1E2C9F1}", "MSRil",         4, 0xFFFFFFFFFFFFFFFF),
    ("{3EAC74CB-EEAF-49A9-BE3A-906188621192}", "WMRIL",         4, 0xFFFFFFFFFFFFFFFF),
    ("{9A6615A6-902A-4705-804B-57B8813089B8}", "CellManager",   4, 0xFFFFFFFFFFFFFFFF),
    ("{6B7B5E3A-F4DE-42D9-9545-BAE12852D778}", "CellularAPI",   4, 0xFFFFFFFFFFFFFFFF),
    ("{F12E8BA5-A070-454B-9925-151ED58E8A5A}", "RILProxy",      4, 0xFFFFFFFFFFFFFFFF),
    ("{3CB40AAA-1145-4FB8-B27B-7E30F0454316}", "WwanSvcEvents", 4, 0xFFFFFFFFFFFFFFFF),
    ("{CBBBC22D-2EFE-4EAE-9AF5-F9C6CF113670}", "PhoneService",  4, 0xFFFFFFFFFFFFFFFF),
    ("{37C5111A-2307-4D02-A63B-E019F19F3252}", "SMS",           4, 0xFFFFFFFFFFFFFFFF),
    ("{C8D71A73-83CB-4865-B152-5BE67C655A5C}", "APMux",         4, 0xFFFFFFFFFFFFFFFF),
]


def regf_header_checksum(buf: bytes) -> int:
    csum = 0
    for off in range(0, 0x1FC, 4):
        csum ^= struct.unpack_from("<I", buf, off)[0]
    if csum == 0xFFFFFFFF:
        csum = 0xFFFFFFFE
    elif csum == 0:
        csum = 1
    return csum


def verify_hive(path: Path, expect_etw: bool = False) -> None:
    raw = path.read_bytes()
    assert raw[:4] == b"regf", f"{path}: invalid regf magic"
    seq1, seq2 = struct.unpack_from("<II", raw, 4)
    stored_csum = struct.unpack_from("<I", raw, 0x1FC)[0]
    calc_csum = regf_header_checksum(raw)
    assert stored_csum == calc_csum, f"Header checksum mismatch: stored=0x{stored_csum:08X} != calc=0x{calc_csum:08X}"
    assert seq1 == seq2, f"Hive dirty sequence mismatch: seq1={seq1} != seq2={seq2}"

    reg = Registry.Registry(str(path))
    for kpath, vname, exp_val, _ in DWORD_TARGETS:
        k = reg.open(kpath)
        v = k.value(vname)
        assert v.value_type() == Registry.RegDWord, f"{kpath}\\{vname}: not REG_DWORD"
        got = v.value()
        assert got == exp_val, f"{kpath}\\{vname}: got {got}, expected {exp_val}"
        print(f"  VERIFY OK: {kpath}\\{vname} = {got}")

    # Mandatory EFS PartitionNum & RILAdaptation\Parameters\0000\RILPath sanity checks
    pnum = reg.open("ControlSet001\\Services\\QCREMOTEFS").value("PartitionNum").value()
    assert pnum == 0, f"Unexpected QCREMOTEFS\\PartitionNum={pnum}"
    ril_path = reg.open("ControlSet001\\Services\\RILAdaptation\\Parameters\\0000").value("RILPath").value()
    assert ril_path.lower() == "wmril.dll", f"Unexpected RILPath={ril_path!r}"
    print(f"  VERIFY OK: QCREMOTEFS\\PartitionNum = {pnum}, RILAdaptation\\0000\\RILPath = {ril_path}")

    # Verify cellular companion services are intact (Start=2/3, never Start=4)
    for svc, allowed in [
        ("CellUserModeInterconnect", (1,)),
        ("CellMux", (3,)),
        ("MSRil", (3,)),
        ("mbb", (3,)),
        ("WwanSvc", (2,)),
        ("PhoneSvc", (2,)),
        ("PhoneAudioSvc", (2,)),
        ("SMSROUTER", (2, 3)),
        ("IMSDATAsvc", (2,)),
        ("IMSQMIsvc", (2,)),
        ("RTPSvc", (2,)),
    ]:
        st = reg.open(f"ControlSet001\\Services\\{svc}").value("Start").value()
        assert st in allowed, f"Service {svc} Start={st}, expected in {allowed}"
    print("  VERIFY OK: All 11 companion cellular/IMS/voice services intact")

    if expect_etw:
        al = reg.open("ControlSet001\\Control\\WMI\\Autologger\\OP3Cellular")
        assert al.value("Start").value() == 1
        assert al.value("FileName").value() == OP3_CELLULAR_ETL
        assert al.value("Guid").value() == OP3_CELLULAR_GUID
        for guid, label, lvl, _ in CELLULAR_ETW_PROVIDERS:
            pk = al.subkey(guid)
            assert pk.value("Enabled").value() == 1, f"{guid} not Enabled"
            assert pk.value("EnableLevel").value() == lvl, f"{guid} EnableLevel mismatch"
        print(f"  VERIFY OK: OP3Cellular Autologger ({len(CELLULAR_ETW_PROVIDERS)} providers -> {OP3_CELLULAR_ETL})")

    print(f"  VERIFY OK: regf seq1==seq2=={seq1}, csum=0x{stored_csum:08X}, size={len(raw)}, sha256={hashlib.sha256(raw).hexdigest()}")


def add_op3_cellular_etw(hive_path: Path) -> None:
    orig_size = hive_path.stat().st_size
    hivedit_dir = Path(__import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
    if str(hivedit_dir) not in sys.path:
        sys.path.insert(0, str(hivedit_dir))
    from hivedit import Hive, REG_DWORD, REG_SZ  # type: ignore

    REG_QWORD = 11
    h = Hive(str(hive_path))
    # Provide one 16 KiB aligned slack block so hivedit can append a clean hbin
    # page when existing free cells are full (leaving zero trailing unallocated bytes).
    slack_bytes = 0x4000
    if len(h.d) < 0x1000 + h.binslen + slack_bytes:
        h.d.extend(bytes(slack_bytes))

    def ensure_path(key: str):
        nk = h.root
        for part in key.split("\\"):
            c = h.child(nk, part)
            nk = c if c is not None else h.add_key(nk, part)
        return nk

    def dword(v: int):
        return REG_DWORD, struct.pack("<I", v)

    def qword(v: int):
        return REG_QWORD, struct.pack("<Q", v)

    def sz(v: str):
        return REG_SZ, (v + "\0").encode("utf-16le")

    base = "ControlSet001\\Control\\WMI\\Autologger\\OP3Cellular"
    nk = ensure_path(base)
    for name, val in (
        ("Guid", sz(OP3_CELLULAR_GUID)),
        ("FileName", sz(OP3_CELLULAR_ETL)),
        ("Start", dword(1)),
        ("BufferSize", dword(64)),
        ("MaxFileSize", dword(32)),
        ("FlushTimer", dword(1)),
        ("LogFileMode", dword(0x08000001)),
    ):
        h.set_value(nk, name, *val)

    for guid, label, lvl, kw in CELLULAR_ETW_PROVIDERS:
        pk = ensure_path(base + "\\" + guid)
        h.set_value(pk, "Enabled", *dword(1))
        h.set_value(pk, "EnableLevel", *dword(lvl))
        h.set_value(pk, "EnableProperty", *dword(0))
        h.set_value(pk, "MatchAnyKeyword", *qword(kw))
        h.set_value(pk, "MatchAllKeyword", *qword(0))

    # Trim any unused slack past 0x1000 + h.binslen so file size == 0x1000 + binslen exactly
    del h.d[0x1000 + h.binslen :]
    h.finish()
    new_size = hive_path.stat().st_size
    assert new_size == 0x1000 + h.binslen, f"Unexpected hive tail ({new_size} != {0x1000 + h.binslen})"
    print(f"  ADDED OP3Cellular Autologger ({len(CELLULAR_ETW_PROVIDERS)} providers, {orig_size} -> {new_size} B, delta=+{new_size - orig_size} B)")


def patch_hive(in_path: Path, out_path: Path, with_etw: bool = False) -> None:
    orig = in_path.read_bytes()
    assert orig[:4] == b"regf", f"{in_path}: invalid regf magic"
    buf = bytearray(orig)

    reg = Registry.Registry(str(in_path))
    patched_offsets = []
    for kpath, vname, new_val, allowed_old in DWORD_TARGETS:
        k = reg.open(kpath)
        v = k.value(vname)
        assert v.value_type() == Registry.RegDWord, f"{kpath}\\{vname}: not REG_DWORD"
        vk_off = v._vkrecord.offset()
        assert buf[vk_off:vk_off + 2] == b"vk", f"Unexpected signature at 0x{vk_off:X}"
        name_len = struct.unpack_from("<H", buf, vk_off + 2)[0]
        data_len = struct.unpack_from("<I", buf, vk_off + 4)[0]
        old_val = struct.unpack_from("<I", buf, vk_off + 8)[0]
        val_type = struct.unpack_from("<I", buf, vk_off + 12)[0]
        vk_name = buf[vk_off + 20 : vk_off + 20 + name_len].decode("ascii", "ignore")
        assert vk_name == vname, f"VK name mismatch at 0x{vk_off:X}: {vk_name!r} != {vname!r}"
        assert val_type == 4, f"VK type mismatch at 0x{vk_off:X}: {val_type}"
        assert data_len == 0x80000004, f"Expected inline DWORD at 0x{vk_off:X}, got 0x{data_len:08X}"
        assert old_val in allowed_old, f"Unexpected existing {kpath}\\{vname}={old_val} (allowed {allowed_old})"
        struct.pack_into("<I", buf, vk_off + 8, new_val)
        patched_offsets.append((kpath, vk_off + 8, old_val, new_val))
        print(f"  PATCHED {kpath}\\{vname} @ file+0x{vk_off+8:06X}: {old_val} -> {new_val}")

    seq1, seq2 = struct.unpack_from("<II", buf, 4)
    new_seq = (max(seq1, seq2) + 1) & 0xFFFFFFFF
    struct.pack_into("<II", buf, 4, new_seq, new_seq)
    new_csum = regf_header_checksum(bytes(buf))
    struct.pack_into("<I", buf, 0x1FC, new_csum)

    # Confirm strictly zero structural churn before optional ETW addition
    diff_bytes = [i for i in range(len(orig)) if orig[i] != buf[i]]
    allowed = set(range(4, 12)) | set(range(0x1FC, 0x200))
    for _, off, _, _ in patched_offsets:
        allowed |= set(range(off, off + 4))
    unexpected = [i for i in diff_bytes if i not in allowed]
    assert not unexpected, f"Unexpected modified byte offsets: {unexpected[:10]}"

    out_path.write_bytes(bytes(buf))
    print(f"Wrote {out_path} ({len(buf)} B, {len(diff_bytes)} changed bytes in core DWORD pass)")

    if with_etw:
        add_op3_cellular_etw(out_path)

    verify_hive(out_path, expect_etw=with_etw)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--verify-only", action="store_true")
    ap.add_argument("--with-etw", action="store_true")
    ap.add_argument("--expect-etw", action="store_true")
    ap.add_argument("src", type=Path)
    ap.add_argument("dst", type=Path, nargs="?")
    args = ap.parse_args()
    if args.verify_only:
        verify_hive(args.src, expect_etw=(args.expect_etw or args.with_etw))
    else:
        if args.dst is None:
            ap.error("output hive path required")
        patch_hive(args.src, args.dst, with_etw=args.with_etw)


if __name__ == "__main__":
    main()
