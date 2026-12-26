#!/usr/bin/env python3
r"""
stage_nfc_safety_hive.py (v2) — Offline zero-churn, zero-growth delta-patcher for SYSTEM hive.

Before booting OP3 with ACPI\PN547 enabled (MsNfcI2c547.dll), configures:
  1. DriverDataBase\DriverPackages\nxppn547.inf_arm_f34fc46ca99607eb\Configurations\NXPPN547_HWID.NT\Device
       - SkipFirmwareDownload   = REG_DWORD 1  (read by MsNfcI2c547!0x10006CDC, PLUGPLAY_REGKEY_DEVICE=0x01)
       - EEPROMWrittenSignature = REG_SZ "{0330504f-544e-0220-0800-001920000001}"
  2. DriverDataBase\...\NXPPN547_HWID.NT\Device\MSNfcI2C547 (v2 FIX!)
       - EEPROMWrittenSignature = REG_SZ "{0330504f-544e-0220-0800-001920000001}"
         (read by MsNfcI2c547!0x1000732C, PLUGPLAY_REGKEY_DEVICE|WDF_REGKEY_DEVICE_SUBKEY=0x101!)
       - HWFailedAttempts       = REG_DWORD 0
  3. If ControlSet001\Enum\ACPI\PN547\0\Device Parameters already exists (post-Run 126/128 live hive):
       - Device Parameters\SkipFirmwareDownload = 1
       - Device Parameters\MSNfcI2C547\EEPROMWrittenSignature = "{0330504f-544e-0220-0800-001920000001}"
         (overwritten IN-PLACE in existing 78-byte cell -> 0 hive bytes consumed!)
       - Device Parameters\MSNfcI2C547\HWFailedAttempts = 0
         (overwritten IN-PLACE in existing inline DWORD -> 0 hive bytes consumed!)
  4. Priority-ordered NFC/I2C8 ETW/WPP providers under ControlSet001\Control\WMI\Autologger\OP3Trace
     (--wpp auto [default]: batches keys into a single lh rebuild & single vk-list per key,
      fitting as many as available free cells allow without ever growing the hive!):
       1. {1b208304-26f2-433d-8781-0512d91b101c}  MsNfcI2c547.dll (WPP)
       2. {ef49a24a-40cd-46d0-8a8a-3623b7a18969}  qci2c8996.sys   (WPP)
       3. {6e6bacf6-5635-4670-bedf-93f55a822f4b}  Microsoft.Windows.Nfc.NfcCx (TraceLogging!)
       4. {696d4914-12a4-422c-a09e-e7e0eb25806a}  NfcCx.dll       (WPP)

Uses hivedit.py via HIVEDIT_DIR or tools/ (zero hive growth,
exact NTFS-size preservation, 2-pass bit-identical idempotent, valid regf header checksum).
"""
import argparse, hashlib, os, shutil, struct, sys, time
from pathlib import Path

sys.path.insert(0, __import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
from hivedit import Hive, BASE, REG_DWORD, REG_SZ

REG_QWORD = 11

REG_SUBPATH_DRIVERDB = [
    "DriverDataBase",
    "DriverPackages",
    "nxppn547.inf_arm_f34fc46ca99607eb",
    "Configurations",
    "NXPPN547_HWID.NT",
    "Device",
]
REG_SUBPATH_ENUM_DP = [
    "ControlSet001", "Enum", "ACPI", "PN547", "0", "Device Parameters"
]
REG_SUBPATH_OP3TRACE = [
    "ControlSet001", "Control", "WMI", "Autologger", "OP3Trace"
]

OP3_EEPROM_SIG = "{0330504f-544e-0220-0800-001920000001}"

# Priority order: highest diagnostic value first
WPP_PROVIDERS = [
    ("{1b208304-26f2-433d-8781-0512d91b101c}", "MsNfcI2c547.dll WPP"),
    ("{ef49a24a-40cd-46d0-8a8a-3623b7a18969}", "qci2c8996.sys WPP"),
    ("{6e6bacf6-5635-4670-bedf-93f55a822f4b}", "Microsoft.Windows.Nfc.NfcCx TraceLogging"),
    ("{696d4914-12a4-422c-a09e-e7e0eb25806a}", "NfcCx.dll WPP"),
]


def _find_vk(h, nk, name):
    cnt = h.u32(nk, 0x24)
    if cnt == 0:
        return None
    lst = h.u32(nk, 0x28)
    target = name.upper()
    for i in range(cnt):
        v = h.u32(lst, 4 * i)
        c = h.cell(v)
        nlen = h.u16(v, 2)
        flags = h.u16(v, 0x10)
        raw_nm = bytes(h.d[c + 0x14:c + 0x14 + nlen])
        nm = raw_nm.decode("latin-1") if (flags & 1) else raw_nm.decode("utf-16le")
        if nm.upper() == target:
            return v
    return None


def _get_val(h, nk, name):
    v = _find_vk(h, nk, name)
    if v is None:
        return None
    c = h.cell(v)
    dlen = h.u32(v, 4)
    doff = h.u32(v, 8)
    vtype = h.u32(v, 0xC)
    if dlen & 0x80000000:
        n = dlen & 0x7FFFFFFF
        raw = bytes(h.d[c + 8:c + 8 + n])
    else:
        dc = h.cell(doff)
        raw = bytes(h.d[dc:dc + dlen])
    return (vtype, raw)


def _set_if_diff(h, nk, name, vtype, raw):
    """Set value with zero churn: skip if identical, overwrite in-place when cell fits."""
    v = _find_vk(h, nk, name)
    if v is not None:
        cur = _get_val(h, nk, name)
        if cur == (vtype, raw):
            return False
        dlen = h.u32(v, 4)
        cur_type = h.u32(v, 0xC)
        # In-place inline DWORD/<=4B overwrite (0 bytes allocated)
        if len(raw) <= 4 and (dlen & 0x80000000) and cur_type == vtype:
            h.w32(v, 4, 0x80000000 | len(raw))
            h.w32(v, 8, struct.unpack("<I", raw.ljust(4, b"\0"))[0])
            return True
        # In-place non-inline data cell overwrite when new payload fits in existing cell (0 bytes allocated!)
        if len(raw) > 4 and not (dlen & 0x80000000) and cur_type == vtype:
            doff = h.u32(v, 8)
            cell_sz = -struct.unpack_from("<i", h.d, BASE + doff)[0]
            if cell_sz - 4 >= len(raw):
                dc = h.cell(doff)
                h.d[dc:dc + len(raw)] = raw
                h.w32(v, 4, len(raw))
                if h.u32(nk, 0x40) < len(raw):
                    h.w32(nk, 0x40, len(raw))
                return True
    h.set_value(nk, name, vtype, raw)
    return True


def _set_values_new_key(h, nk, items):
    """Populate a brand-new key (0 existing values) with a single vk-list allocation (zero fragmentation)."""
    assert h.u32(nk, 0x24) == 0
    vks = []
    max_nlen = 0
    max_dlen = 0
    for name, vtype, raw in items:
        nm = name.encode("latin-1")
        if len(raw) <= 4:
            size = 0x80000000 | len(raw)
            doff = struct.unpack("<I", raw.ljust(4, b"\0"))[0]
        else:
            size = len(raw)
            doff = h.put(raw)
        vk = h.put(struct.pack("<2sHIIIHH", b"vk", len(nm), size, doff, vtype, 1, 0) + nm)
        vks.append(vk)
        max_nlen = max(max_nlen, 2 * len(nm))
        max_dlen = max(max_dlen, len(raw))
    vlist = h.put(b"".join(struct.pack("<I", v) for v in vks))
    h.w32(nk, 0x24, len(vks))
    h.w32(nk, 0x28, vlist)
    h.w32(nk, 0x3C, max_nlen)
    h.w32(nk, 0x40, max_dlen)


def _add_subkeys_batch(h, parent, names):
    """Add multiple subkeys under parent with a SINGLE lh-list rebuild (zero lh fragmentation)."""
    if not names:
        return {}
    sec = h.u32(parent, 0x2C)
    now = int((time.time() + 11644473600) * 1e7)
    created = {}
    for name in names:
        nm = name.encode("latin-1")
        nk = struct.pack(
            "<2sHQIIIIIIIIIIIIIIIHH",
            b"nk", 0x20, now, 0, parent, 0, 0, 0xFFFFFFFF, 0xFFFFFFFF,
            0, 0xFFFFFFFF, sec, 0xFFFFFFFF, 0, 0, 0, 0, 0, len(nm), 0
        ) + nm
        off = h.put(nk)
        h.w32(sec, 0x0C, h.u32(sec, 0x0C) + 1)
        if h.u32(parent, 0x34) < 2 * len(nm):
            h.w32(parent, 0x34, 2 * len(nm))
        created[name] = off

    old = h.u32(parent, 0x1C) if h.u32(parent, 0x14) else None
    assert old is None or bytes(h.d[h.cell(old):h.cell(old) + 2]) != b"ri", "ri parent not expected here"
    kids = sorted(h.subkeys(parent) + list(created.values()), key=lambda k: h.name(k).upper())
    body = struct.pack("<2sH", b"lh", len(kids)) + b"".join(
        struct.pack("<II", k, h.lh_hash(h.name(k))) for k in kids
    )
    if old is not None and -struct.unpack_from("<i", h.d, BASE + old)[0] - 4 >= len(body):
        lst = old
        h.d[h.cell(old):h.cell(old) + len(body)] = body
    else:
        if old is not None:
            h.free(old)
        lst = h.put(body)
    h.w32(parent, 0x14, len(kids))
    h.w32(parent, 0x1C, lst)
    return created


def _walk_existing(h, parts):
    nk = h.root
    for part in parts:
        nk = h.child(nk, part)
        if nk is None:
            return None
    return nk


def _ensure_child(h, nk, name):
    c = h.child(nk, name)
    if c is not None:
        return c, False
    return h.add_key(nk, name), True


def _walk_create(h, parts):
    nk = h.root
    created = 0
    for part in parts:
        nk, is_new = _ensure_child(h, nk, part)
        created += int(is_new)
    return nk, created


def _try_add_wpp_providers(h, nk_trace, count, items_factory):
    """Try adding up to `count` missing WPP providers atomically without growing the hive."""
    missing = [(g, lbl) for (g, lbl) in WPP_PROVIDERS[:count] if h.child(nk_trace, g) is None]
    if not missing:
        return 0, []
    snap = bytearray(h.d)
    snap_bins = h.binslen
    try:
        created = _add_subkeys_batch(h, nk_trace, [g for g, _ in missing])
        for g, _lbl in missing:
            _set_values_new_key(h, created[g], items_factory())
        return len(missing), [g for g, _ in missing]
    except SystemExit:
        h.d[:] = snap
        h.binslen = snap_bins
        return None, []


def patch_system_hive(src_path, dst_path, wpp_mode="auto"):
    if os.path.abspath(src_path) != os.path.abspath(dst_path):
        shutil.copyfile(src_path, dst_path)
    orig_size = os.path.getsize(dst_path)

    h = Hive(dst_path)
    seq_before = struct.unpack_from("<II", h.d, 4)
    changes = 0

    sig_raw = (OP3_EEPROM_SIG + "\0").encode("utf-16le")
    dw1 = struct.pack("<I", 1)
    dw0 = struct.pack("<I", 0)
    dw5 = struct.pack("<I", 5)
    dwff = struct.pack("<I", 0xFFFFFFFF)
    qwff = struct.pack("<Q", 0xFFFFFFFFFFFFFFFF)

    # 1. DriverDataBase Device + Device\MSNfcI2C547
    nk_dev, c_new = _walk_create(h, REG_SUBPATH_DRIVERDB)
    changes += c_new
    changes += int(_set_if_diff(h, nk_dev, "SkipFirmwareDownload", REG_DWORD, dw1))
    changes += int(_set_if_diff(h, nk_dev, "EEPROMWrittenSignature", REG_SZ, sig_raw))

    nk_sub = h.child(nk_dev, "MSNfcI2C547")
    if nk_sub is None:
        nk_sub = h.add_key(nk_dev, "MSNfcI2C547")
        _set_values_new_key(h, nk_sub, [
            ("EEPROMWrittenSignature", REG_SZ, sig_raw),
            ("HWFailedAttempts", REG_DWORD, dw0),
        ])
        changes += 3
    else:
        changes += int(_set_if_diff(h, nk_sub, "EEPROMWrittenSignature", REG_SZ, sig_raw))
        changes += int(_set_if_diff(h, nk_sub, "HWFailedAttempts", REG_DWORD, dw0))

    # 2. Existing Enum\ACPI\PN547\0\Device Parameters (live post-Run-126/128 hive: 0-byte in-place!)
    nk_enum_dp = _walk_existing(h, REG_SUBPATH_ENUM_DP)
    enum_touched = False
    if nk_enum_dp is not None:
        enum_touched = True
        changes += int(_set_if_diff(h, nk_enum_dp, "SkipFirmwareDownload", REG_DWORD, dw1))
        changes += int(_set_if_diff(h, nk_enum_dp, "EEPROMWrittenSignature", REG_SZ, sig_raw))
        nk_enum_sub = h.child(nk_enum_dp, "MSNfcI2C547")
        if nk_enum_sub is None:
            nk_enum_sub = h.add_key(nk_enum_dp, "MSNfcI2C547")
            _set_values_new_key(h, nk_enum_sub, [
                ("EEPROMWrittenSignature", REG_SZ, sig_raw),
                ("HWFailedAttempts", REG_DWORD, dw0),
            ])
            changes += 3
        else:
            changes += int(_set_if_diff(h, nk_enum_sub, "EEPROMWrittenSignature", REG_SZ, sig_raw))
            changes += int(_set_if_diff(h, nk_enum_sub, "HWFailedAttempts", REG_DWORD, dw0))

    # 3. OP3Trace Autologger WPP/TraceLogging providers (batch zero-growth)
    wpp_present = []
    if wpp_mode != "none":
        nk_trace = _walk_existing(h, REG_SUBPATH_OP3TRACE)
        if nk_trace is not None:
            def wpp_items():
                return [
                    ("Enabled", REG_DWORD, dw1),
                    ("EnableLevel", REG_DWORD, dw5),
                    ("EnableFlags", REG_DWORD, dwff),
                    ("MatchAnyKeyword", REG_QWORD, qwff),
                ]
            # First ensure any already-present target providers have exact values
            for g, _lbl in WPP_PROVIDERS:
                nk_p = h.child(nk_trace, g)
                if nk_p is not None:
                    for name, vt, raw in wpp_items():
                        changes += int(_set_if_diff(h, nk_p, name, vt, raw))
            # Then batch-add as many missing providers as fit without growing the hive
            max_n = 2 if wpp_mode == "core" else len(WPP_PROVIDERS)
            for try_n in range(max_n, 0, -1):
                res, added = _try_add_wpp_providers(h, nk_trace, try_n, wpp_items)
                if res is not None:
                    changes += res * 5
                    break
            wpp_present = [g for g, _ in WPP_PROVIDERS if h.child(nk_trace, g) is not None]

    if changes > 0:
        h.finish()

    new_size = os.path.getsize(dst_path)
    assert new_size == orig_size, f"Hive size changed ({orig_size} -> {new_size})!"

    h2 = Hive(dst_path)
    seq_after = struct.unpack_from("<II", h2.d, 4)
    chk_stored = struct.unpack_from("<I", h2.d, 0x1FC)[0]
    chk_calc = 0
    for i in range(0, 0x1FC, 4):
        chk_calc ^= struct.unpack_from("<I", h2.d, i)[0]
    assert chk_stored == chk_calc, f"regf checksum mismatch ({chk_stored:#x} != {chk_calc:#x})!"

    # Independent readback assertions
    nk_v = _walk_existing(h2, REG_SUBPATH_DRIVERDB)
    nk_vs = _walk_existing(h2, REG_SUBPATH_DRIVERDB + ["MSNfcI2C547"])
    assert _get_val(h2, nk_v, "SkipFirmwareDownload") == (REG_DWORD, dw1)
    assert _get_val(h2, nk_v, "EEPROMWrittenSignature") == (REG_SZ, sig_raw)
    assert _get_val(h2, nk_vs, "EEPROMWrittenSignature") == (REG_SZ, sig_raw)
    assert _get_val(h2, nk_vs, "HWFailedAttempts") == (REG_DWORD, dw0)

    if enum_touched:
        nk_e = _walk_existing(h2, REG_SUBPATH_ENUM_DP)
        nk_es = _walk_existing(h2, REG_SUBPATH_ENUM_DP + ["MSNfcI2C547"])
        assert _get_val(h2, nk_e, "SkipFirmwareDownload") == (REG_DWORD, dw1)
        assert _get_val(h2, nk_e, "EEPROMWrittenSignature") == (REG_SZ, sig_raw)
        assert _get_val(h2, nk_es, "EEPROMWrittenSignature") == (REG_SZ, sig_raw)
        assert _get_val(h2, nk_es, "HWFailedAttempts") == (REG_DWORD, dw0)

    for g in wpp_present:
        nk_p = _walk_existing(h2, REG_SUBPATH_OP3TRACE + [g])
        assert nk_p is not None
        assert _get_val(h2, nk_p, "Enabled") == (REG_DWORD, dw1)
        assert _get_val(h2, nk_p, "EnableLevel") == (REG_DWORD, dw5)
        assert _get_val(h2, nk_p, "EnableFlags") == (REG_DWORD, dwff)
        assert _get_val(h2, nk_p, "MatchAnyKeyword") == (REG_QWORD, qwff)

    fc = list(h2.free_cells())
    free_rem = sum(s for _, s in fc)
    sha = hashlib.sha256(open(dst_path, "rb").read()).hexdigest()
    print(
        f"OK: {dst_path} size={new_size} (unchanged) seq={seq_before}->{seq_after} "
        f"changes={changes} enum_reset={enum_touched} wpp_present={len(wpp_present)}/{len(WPP_PROVIDERS)} "
        f"free_rem={free_rem}B sha256={sha}"
    )
    if wpp_present:
        print("  WPP/ETW active:", ", ".join(wpp_present))
    return sha


def main():
    ap = argparse.ArgumentParser(description="Stage OP3 NFC v2 safety & ETW/WPP tracing into SYSTEM hive")
    ap.add_argument("src", help="Source replayed SYSTEM hive")
    ap.add_argument("dst", help="Destination patched SYSTEM hive")
    ap.add_argument("--wpp", choices=["auto", "core", "none"], default="auto",
                    help="WPP/TraceLogging providers to enable in OP3Trace (default: auto)")
    ap.add_argument("--verify-idempotent", action="store_true", help="Run 2-pass bit-identical idempotency self-test")
    args = ap.parse_args()

    s1 = patch_system_hive(args.src, args.dst, wpp_mode=args.wpp)
    if args.verify_idempotent:
        tmp2 = args.dst + ".pass2_tmp"
        try:
            s2 = patch_system_hive(args.dst, tmp2, wpp_mode=args.wpp)
            assert s1 == s2, f"PASS 2 SHA mismatch ({s1} != {s2})!"
            print("IDEMPOTENCY_PASS: 2nd pass produced 0 changes & bit-identical hive (zero churn)")
        finally:
            if os.path.exists(tmp2):
                os.remove(tmp2)


if __name__ == "__main__":
    main()
