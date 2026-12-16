#!/usr/bin/env python3
r"""
unlock_nonremovable_hp_srd.py — Minimal 1-bit StateRepository-Machine.srd unlocker for the
3 HP OEM packages gated by AppXDeploymentServer.dll!0x100b73b4 (Xap.Flags bit 0 == 0 ->
Event 828 / 0x80070032 "This app cannot be uninstalled on a per-user basis.").

MACHINE-CODE PROOF (MainOS\Windows\System32\AppXDeploymentServer.dll 10.0.14393.953):
  - 0x100b73ac: StateRepository::Entity::Xap::FindByPackage(db, pkgId, &xap)
  - 0x100b73b4: ldr r3, [sp, #0x1b4]  ; xap.Flags (offset +0x54)
  - 0x100b73b6: tst r3, r6            ; bit 0 (AllowUninstall)
  - 0x100b73b8: bne 0x100b7448        ; bit 0 == 1 -> allow official RemovePackageAsync!
  - 0x100b73c8..0x100b742e: else emit Event 828 (0x33c) + 0x80070032!
  - Confirmed live in Run 139: HPOOBEWinMobile (0x20000581, bit 0 == 1) uninstalled cleanly
    (HTTP 200 OK), while ONLY the 3 apps with 0x20000580 (bit 0 == 0) failed with 0x80070032:
      - AD2F1837.HPDisplayTools_1.0.25.0_arm__v10z8vjag6ke6   (0x20000580 -> 0x20000581)
      - AD2F1837.HPEmergencyCall_1.0.2.0_arm__v10z8vjag6ke6   (0x20000580 -> 0x20000581)
      - AD2F1837.HPSettings_1.2.4.0_arm__v10z8vjag6ke6        (0x20000580 -> 0x20000581)

STRICT NTFS & SQLITE SAFETY INVARIANTS:
  1. Never mutates input files; copies .srd (+ optional -wal/-shm sidecars) to output path.
  2. Preserves Windows StateRepository's native PRAGMA journal_mode=wal (header bytes 18..19 = 2,2),
     merges any existing -wal via PRAGMA wal_checkpoint(TRUNCATE), flips ONLY bit 0 (`Flags | 1`)
     on the exact allowlisted AD2F1837.* rows whose `(Flags & 1) == 0`, and re-checkpoints
     PRAGMA wal_checkpoint(TRUNCATE) so output size stays unchanged (safe for NTFS inode-preserving
     `cat >` write-back on sda19!).
  3. Hard-asserts ZERO non-allowlisted rows modified (verifying Continuum 42EB8343 & MiracastView
     906BEEDA byte-identical), PRAGMA integrity_check == 'ok', PRAGMA foreign_key_check == [],
     and verifies reopening cleanly with a 0-byte -wal file.
"""
import argparse
import hashlib
import shutil
import sqlite3
from pathlib import Path

ALLOWLIST_PREFIXES = (
    "AD2F1837.HPDisplayTools_",
    "AD2F1837.HPEmergencyCall_",
    "AD2F1837.HPSettings_",
)

PROTECTED_CHECK_PREFIXES = (
    "42EB8343-F0BF-4208-BCC6-52F5E308E81B_",  # Microsoft Continuum
    "906BEEDA-B7E6-4DDC-BA8D-AD5031223EF9_",  # Microsoft MiracastView
)


def sha256_file(p: Path) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def snapshot_xap(conn: sqlite3.Connection):
    rows = conn.execute(
        """
        SELECT x._XapID, p.PackageFullName, x.Flags
        FROM Xap x
        JOIN Package p ON x.Package = p._PackageID
        ORDER BY x._XapID
        """
    ).fetchall()
    return {xid: (pfn, flags) for xid, pfn, flags in rows}


def unlock_srd(src: Path, dst: Path, include_sidecars: bool = True):
    dst.parent.mkdir(parents=True, exist_ok=True)
    for suf in ("", "-wal", "-shm"):
        dp = Path(str(dst) + suf)
        if dp.exists():
            dp.unlink()
    shutil.copyfile(src, dst)
    orig_size = src.stat().st_size
    had_wal = False
    if include_sidecars:
        for suf in ("-wal", "-shm"):
            sp = Path(str(src) + suf)
            if sp.exists():
                shutil.copyfile(sp, Path(str(dst) + suf))
                if suf == "-wal" and sp.stat().st_size > 0:
                    had_wal = True

    conn = sqlite3.connect(str(dst))
    try:
        # Merge any incoming WAL first so snapshot reflects full committed live state
        conn.execute("PRAGMA wal_checkpoint(TRUNCATE)").fetchall()
        jmode_before = conn.execute("PRAGMA journal_mode").fetchone()[0].lower()

        before = snapshot_xap(conn)

        to_update = []
        for xid, (pfn, flags) in before.items():
            if any(pfn.startswith(pref) for pref in ALLOWLIST_PREFIXES):
                assert pfn.startswith("AD2F1837.") and pfn.endswith("_v10z8vjag6ke6"), f"Unexpected match: {pfn}"
                if (flags & 1) == 0:
                    to_update.append((xid, pfn, flags, flags | 1))

        if to_update:
            with conn:
                for xid, pfn, old_flags, new_flags in to_update:
                    conn.execute("UPDATE Xap SET Flags = ? WHERE _XapID = ?", (new_flags, xid))

        after = snapshot_xap(conn)
        assert set(before.keys()) == set(after.keys()), "Xap row set changed unexpectedly!"
        changed_rows = []
        for xid in before:
            pfn_b, fl_b = before[xid]
            pfn_a, fl_a = after[xid]
            assert pfn_b == pfn_a, f"PackageFullName changed for _XapID={xid}"
            if fl_b != fl_a:
                if not any(pfn_a.startswith(pref) for pref in ALLOWLIST_PREFIXES):
                    raise AssertionError(f"SAFETY ABORT: non-allowlisted row modified: {pfn_a}")
                assert (fl_a ^ fl_b) == 1, f"Expected single bit-0 flip, got {fl_b:#x} -> {fl_a:#x}"
                changed_rows.append((xid, pfn_a, fl_b, fl_a))

        # Explicitly verify Continuum & MiracastView untouched
        for xid, (pfn, flags) in after.items():
            if any(pfn.startswith(pref) for pref in PROTECTED_CHECK_PREFIXES):
                assert before[xid] == after[xid], f"Protected app mutated: {pfn}"

        # Integrity + FK check
        ic = conn.execute("PRAGMA integrity_check").fetchall()
        assert ic == [("ok",)], f"integrity_check failed: {ic}"
        fk = conn.execute("PRAGMA foreign_key_check").fetchall()
        assert fk == [], f"foreign_key_check failed: {fk}"

        # Flush cleanly into main .srd while preserving native WAL journal_mode
        ckpt = conn.execute("PRAGMA wal_checkpoint(TRUNCATE)").fetchall()
        assert ckpt and ckpt[0][0] == 0 and ckpt[0][1] == ckpt[0][2], f"Incomplete WAL checkpoint: {ckpt}"
        jmode_after = conn.execute("PRAGMA journal_mode").fetchone()[0].lower()
        assert jmode_after == jmode_before, f"journal_mode changed: {jmode_before} -> {jmode_after}"
    finally:
        conn.close()

    # Verify sidecars cleaned by SQLite close and remove any empty leftovers
    for suf in ("-wal", "-shm"):
        sp = Path(str(dst) + suf)
        if sp.exists():
            assert sp.stat().st_size == 0, f"Non-empty sidecar after checkpoint: {sp} ({sp.stat().st_size} B)"
            sp.unlink()

    out_size = dst.stat().st_size
    # Verify header preserves SQLite WAL version bytes (18=2, 19=2) when source was WAL
    hdr = dst.read_bytes()[:24]
    assert hdr[:16] == b"SQLite format 3\x00", "Bad SQLite magic"
    if jmode_before == "wal":
        assert hdr[18] == 2 and hdr[19] == 2, f"Expected WAL header bytes (2,2), got ({hdr[18]},{hdr[19]})"

    return changed_rows, ckpt, orig_size, out_size, jmode_after, had_wal


def main():
    ap = argparse.ArgumentParser(description="Minimal 1-bit StateRepository-Machine.srd HP Xap.Flags unlocker")
    ap.add_argument("--in", dest="inp", type=Path, required=True, help="Input StateRepository-Machine.srd")
    ap.add_argument("--out", dest="out", type=Path, required=True, help="Output unlocked .srd")
    ap.add_argument("--no-sidecars", action="store_true", help="Do not copy -wal/-shm sidecars")
    ap.add_argument("--check-idempotent", action="store_true", help="Verify pass-2 makes 0 changes + 0-byte WAL reopen")
    args = ap.parse_args()

    changed, ckpt, orig_sz, out_sz, jmode, had_wal = unlock_srd(args.inp, args.out, include_sidecars=not args.no_sidecars)
    sha1 = sha256_file(args.out)
    print(
        f"PASS 1: changed_rows={len(changed)} journal_mode={jmode} wal_checkpoint={ckpt} "
        f"size={orig_sz}->{out_sz} (zero_growth={orig_sz==out_sz}) had_wal={had_wal} sha256={sha1}"
    )
    for xid, pfn, old_f, new_f in changed:
        print(f"  _XapID={xid}: {pfn}  {old_f:#010x} -> {new_f:#010x}")

    if args.check_idempotent:
        p2 = Path(str(args.out) + ".pass2")
        changed2, _, _, out_sz2, jmode2, _ = unlock_srd(args.out, p2, include_sidecars=False)
        # Also test reopening with an empty 0-byte -wal (simulating TWRP `: > -wal` in-place staging!)
        wal_zero = Path(str(p2) + "-wal")
        wal_zero.write_bytes(b"")
        c2 = sqlite3.connect(str(p2))
        assert c2.execute("PRAGMA integrity_check").fetchall() == [("ok",)]
        flags_check = c2.execute(
            "SELECT p.PackageFullName, x.Flags FROM Xap x JOIN Package p ON x.Package=p._PackageID "
            "WHERE p.PackageFullName LIKE 'AD2F1837.%'"
        ).fetchall()
        c2.close()
        assert all((fl & 1) == 1 for _, fl in flags_check), f"Bit 0 not set: {flags_check}"
        for suf in ("", "-wal", "-shm"):
            fp = Path(str(p2) + suf)
            if fp.exists():
                fp.unlink()
        assert len(changed2) == 0 and out_sz2 == out_sz and jmode2 == jmode, "Pass 2 was not idempotent!"
        print(f"PASS 2 (idempotent + 0B-WAL reopen): changed_rows=0 journal_mode={jmode2} all_hp_bit0=1 OK")


if __name__ == "__main__":
    main()
