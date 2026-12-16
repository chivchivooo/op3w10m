#!/sbin/sh
# stage_modem_gps_v2.sh — TWRP 3.7.0 POSIX /sbin/sh WOF-safe, NTFS-inode-safe,
# AccountProvSvc/SecMgr-safe & EFS-SAFE staging script for OnePlus 3 Stage-1
# Modem PIL + GPS + SIM/MBB.
#
# CRITICAL FIX vs v1 (Run 124 dwm.exe 0xC0000135 / PhoneProvisioner 0xC0000022):
#   - On OnePlus 3 W10M, MainOS\DPP (Inode 40) is a LIVE NTFS volume mount point
#     (0xA0000003 -> \??\Volume{052c2aa5-0375-4a98-b0a2-1289c0f06209}\) backed by
#     sda17 (PLAT, 16 MiB 4K FAT16, GUID 543c031a-4cb6-4897-affe-4b485768a8ad).
#   - Every boot at t~14s, AccountProvSvc.dll!0x100102be calls 0x10016bf4(L"C:\DPP"):
#     it reads C:\DPP's 0xA0000003 reparse target (0x100174c8) and sends \\.\SecMgr
#     IOCTL 0x0022E028 (SecMgr.sys!0x10005d48), which applies a NULL DACL +
#     FILE_DEVICE_SECURE_OPEN (0x100) to the underlying volume DEVICE_OBJECT.
#   - v1 replaced MainOS\DPP with a plain directory on MainOS (C:), causing
#     0x100174c8 to fail and fall back to literal "C:\DPP" on \Device\HarddiskVolume16
#     (MainOS C:), locking down C: against ALL AppContainer (S-1-15-2-*) tokens!
#   - v2 NEVER modifies MainOS\DPP (asserts its 0xA0000003 mount point stays intact)
#     and stages bootmodem_fs{1,2,g,c} directly onto sda17 (PLAT = live C:\DPP),
#     which has ~14.7 MiB free on 4K FAT16 and preserves PLAT\QCOM\BT.PROVISION!
#
# CRITICAL EFS SAFETY GUARANTEE:
#   - NEVER opens, mounts, reads, or writes OP3 physical modemst1, modemst2,
#     fsc, fsg, or persist partitions!
#   - Touches ONLY MainOS (sda16) and PLAT (sda17 = live C:\DPP).
#   - Stages PC copies of backup/modemst1.img, modemst2.img, fsg.img, and
#     bootmodem_fsc.zero4k into sda17 (PLAT = C:\DPP) paired with
#     QCREMOTEFS\FileBased=1 (in BOTH ControlSet001\Services AND DriverDatabase).
#
# Usage (inside TWRP 3.7.0 after adb push of staged files to /tmp/modem_gps_stage/):
#   sh /tmp/modem_gps_stage/stage_modem_gps_v2.sh
#   sh /tmp/modem_gps_stage/stage_modem_gps_v2.sh --rollback
#
# Expected files inside STAGE_DIR (default /tmp/modem_gps_stage):
#   qcdsp1v28996.op3.mbn   (OP3 signed MBA, 213,824 B)
#   qcdsp28996.op3.mbn   (OP3 signed merged MPSS, 53,610,984 B)
#   modemst1.img         (PC copy of backup/modemst1.img, 2,097,152 B)
#   modemst2.img         (PC copy of backup/modemst2.img, 2,097,152 B)
#   fsg.img              (PC copy of backup/fsg.img, 2,097,152 B)
#   bootmodem_fsc.zero4k (4,096 B zero cookie file)
#   SYSTEM.rfs_filebased (live SYSTEM patched via patch_system_rfs_filebased.py)

set -eu

MODE="stage"
if [ "${1:-}" = "--rollback" ]; then
    MODE="rollback"
elif [ -n "${1:-}" ]; then
    echo "Usage: $0 [--rollback]" >&2
    exit 2
fi

MOCK_NO_MOUNT="${MOCK_NO_MOUNT:-0}"
SKIP_BY_NAME_CHECK="${SKIP_BY_NAME_CHECK:-0}"
DEV_MAINOS="${DEV_MAINOS:-/dev/block/sda16}"
DEV_PLAT="${DEV_PLAT:-/dev/block/sda17}"
MNT_MAINOS="${MNT_MAINOS:-/tmp/mainos_modem_gps_v2}"
MNT_PLAT="${MNT_PLAT:-/tmp/plat_modem_gps_v2}"
STAGE_DIR="${STAGE_DIR:-/tmp/modem_gps_stage}"
MOUNT_NTFS="${MOUNT_NTFS:-/sbin/mount.ntfs}"
FSCK_NTFS="${FSCK_NTFS:-/sbin/fsck.ntfs}"
FSCK_FAT="${FSCK_FAT:-/sbin/fsck.fat}"

EXP_MBA_SHA="090024b29c1462fe5415cacb0991d8b2330cf0d63c32e2d71a0d2b57b9f343a7"
EXP_MPSS_SHA="58ae9932f2371e3102bd38e673b39aab2568f5e8c0633522e304f2b38a522ac8"
EXP_FSC_SHA="ad7facb2586fc6e966c004d7d1d16b024f5805ff7cb47c7a85dabd8b48892ca7"
DPP_VOL_GUID="Volume{052c2aa5-0375-4a98-b0a2-1289c0f06209}"

SRC_MBA="$STAGE_DIR/qcdsp1v28996.op3.mbn"
SRC_MPSS="$STAGE_DIR/qcdsp28996.op3.mbn"
SRC_FS1="$STAGE_DIR/modemst1.img"
SRC_FS2="$STAGE_DIR/modemst2.img"
SRC_FSG="$STAGE_DIR/fsg.img"
SRC_FSC="$STAGE_DIR/bootmodem_fsc.zero4k"
SRC_HIVE="$STAGE_DIR/SYSTEM.rfs_filebased"

SYS32="$MNT_MAINOS/Windows/System32"
CFG_DIR="$SYS32/config"
DST_MBA="$SYS32/qcdsp1v28996.mbn"
DST_MPSS="$SYS32/qcdsp28996.mbn"
DST_HIVE="$CFG_DIR/SYSTEM"
BAK_HIVE="$CFG_DIR/SYSTEM.pre_modem_gps"
LOG1="$CFG_DIR/SYSTEM.LOG1"
LOG2="$CFG_DIR/SYSTEM.LOG2"
DPP_LINK="$MNT_MAINOS/DPP"
DPP_BAK="$MNT_MAINOS/DPP.bak_reparse"
RFS_MPSS_DIR="$MNT_MAINOS/Program Files/Qualcomm/rfs/msm/mpss"

die() {
    echo "ERROR: $*" >&2
    exit 1
}

sha256_of() {
    sha256sum "$1" | awk '{print $1}'
}

is_dev_mounted() {
    grep -q "^$1[[:space:]]" /proc/mounts 2>/dev/null
}

is_mnt_mounted() {
    grep -q "[[:space:]]$1[[:space:]]" /proc/mounts 2>/dev/null
}

unmount_all_clean() {
    cd /
    sync
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        return 0
    fi
    if is_mnt_mounted "$MNT_PLAT"; then
        umount "$MNT_PLAT"
    fi
    if is_mnt_mounted "$MNT_MAINOS"; then
        umount "$MNT_MAINOS"
    fi
    if is_dev_mounted "$DEV_PLAT"; then
        echo "ERROR: $DEV_PLAT is still mounted in /proc/mounts" >&2
        grep "^$DEV_PLAT[[:space:]]" /proc/mounts >&2 || true
        exit 1
    fi
    if is_dev_mounted "$DEV_MAINOS"; then
        echo "ERROR: $DEV_MAINOS is still mounted in /proc/mounts" >&2
        grep "^$DEV_MAINOS[[:space:]]" /proc/mounts >&2 || true
        exit 1
    fi
}

mount_both_mode() {
    mode="$1"
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        [ -d "$SYS32" ] && [ -d "$CFG_DIR" ] || die "MOCK_NO_MOUNT=1 requires $SYS32 and $CFG_DIR"
        [ -d "$MNT_PLAT" ] || die "MOCK_NO_MOUNT=1 requires $MNT_PLAT"
        return 0
    fi
    if [ "$SKIP_BY_NAME_CHECK" != "1" ]; then
        by_mainos="$(readlink /dev/block/bootdevice/by-name/MainOS 2>/dev/null || true)"
        by_plat="$(readlink /dev/block/bootdevice/by-name/PLAT 2>/dev/null || true)"
        [ "$by_mainos" = "$DEV_MAINOS" ] || die "MainOS symlink mismatch: got '$by_mainos', expected '$DEV_MAINOS'"
        [ "$by_plat" = "$DEV_PLAT" ] || die "PLAT symlink mismatch: got '$by_plat', expected '$DEV_PLAT'"
    fi
    mkdir -p "$MNT_MAINOS" "$MNT_PLAT"
    if is_dev_mounted "$DEV_MAINOS" || is_dev_mounted "$DEV_PLAT"; then
        grep -E "^($DEV_MAINOS|$DEV_PLAT)[[:space:]]" /proc/mounts >&2 || true
        die "MainOS or PLAT already mounted; refusing double-mount"
    fi
    if [ "$mode" = "rw" ]; then
        "$FSCK_NTFS" -d "$DEV_MAINOS"
        "$MOUNT_NTFS" -o rw "$DEV_MAINOS" "$MNT_MAINOS"
        rc=0
        "$FSCK_FAT" -a "$DEV_PLAT" || rc=$?
        [ "$rc" -le 1 ] || die "fsck.fat failed on $DEV_PLAT (rc=$rc)"
        mount -t vfat -o rw "$DEV_PLAT" "$MNT_PLAT"
    else
        "$MOUNT_NTFS" -o ro "$DEV_MAINOS" "$MNT_MAINOS"
        mount -t vfat -o ro "$DEV_PLAT" "$MNT_PLAT"
    fi
}

assert_plat_signature() {
    [ -d "$MNT_PLAT/ACPI" ] && [ -d "$MNT_PLAT/Provision" ] || \
        die "$MNT_PLAT does not look like PLAT (missing ACPI/Provision dirs); refusing to write"
}

assert_mainos_dpp_mountpoint_intact() {
    if [ -e "$DPP_BAK" ] || [ -L "$DPP_BAK" ]; then
        die "Stale $DPP_BAK found from v1 stager! Run --rollback first so MainOS\\DPP mount point is restored."
    fi
    if [ -d "$DPP_LINK" ] && [ ! -L "$DPP_LINK" ]; then
        die "MainOS\\DPP is a plain directory instead of the 0xA0000003 volume mount point (would trigger AccountProvSvc/SecMgr C: lockdown!). Restore DPP mount point first."
    fi
    [ -L "$DPP_LINK" ] || die "MainOS\\DPP mount-point symlink is missing!"
    dpp_tgt="$(readlink "$DPP_LINK" 2>/dev/null || true)"
    case "$dpp_tgt" in
        *"$DPP_VOL_GUID"*) : ;;
        *) die "MainOS\\DPP mount-point target unexpected: '$dpp_tgt' (expected *$DPP_VOL_GUID*)" ;;
    esac
}

assert_plat_free_space() {
    avail_kb="$(df -k "$MNT_PLAT" | awk 'END { print $(NF-2) }')"
    case "$avail_kb" in
        ''|*[!0-9]*) die "Unable to parse free KB on $MNT_PLAT (got '$avail_kb')" ;;
    esac
    existing_kb=0
    for f in bootmodem_fs1 bootmodem_fs2 bootmodem_fsg bootmodem_fsc; do
        if [ -f "$MNT_PLAT/$f" ]; then
            sz_b="$(wc -c < "$MNT_PLAT/$f" | awk '{print $1}')"
            existing_kb=$((existing_kb + (sz_b + 1023) / 1024))
        fi
    done
    total_avail_kb=$((avail_kb + existing_kb))
    if [ "$total_avail_kb" -lt 8500 ] || [ "$avail_kb" -lt 2500 ]; then
        die "Insufficient free space on $MNT_PLAT: avail=${avail_kb}KB existing=${existing_kb}KB (need >=8500KB total and >=2500KB headroom)"
    fi
    echo "PLAT free space OK: avail=${avail_kb}KB existing_efs=${existing_kb}KB"
}

wof_safe_stage() {
    src="$1"
    dst="$2"
    exp_sha="$3"
    bak="${dst}.bak_stock"
    tmp="${dst}.tmp_modem"

    rm -f "$tmp"
    cp "$src" "$tmp"
    sync
    got_tmp="$(sha256_of "$tmp")"
    [ "$got_tmp" = "$exp_sha" ] || { rm -f "$tmp"; die "Temp SHA mismatch for $dst"; }

    if [ ! -e "$bak" ] && [ ! -L "$bak" ]; then
        if [ -e "$dst" ] || [ -L "$dst" ]; then
            mv "$dst" "$bak"
            echo "Preserved stock: $bak"
        fi
    else
        rm -f "$dst"
    fi
    mv -f "$tmp" "$dst"
    sync
}

stage_plat_file() {
    src="$1"
    dst="$2"
    exp_sha="$3"
    tmp="${dst}.tmp_modem"

    rm -f "$tmp"
    cp "$src" "$tmp"
    sync
    got_tmp="$(sha256_of "$tmp")"
    [ "$got_tmp" = "$exp_sha" ] || { rm -f "$tmp"; die "PLAT temp SHA mismatch for $dst"; }
    mv -f "$tmp" "$dst"
    sync
}

trap 'unmount_all_clean || true' EXIT

if [ "$MODE" = "stage" ]; then
    for f in "$SRC_MBA" "$SRC_MPSS" "$SRC_FS1" "$SRC_FS2" "$SRC_FSG" "$SRC_FSC" "$SRC_HIVE"; do
        [ -f "$f" ] || die "Missing staged input: $f"
    done

    HIVE_MAGIC="$(dd if="$SRC_HIVE" bs=4 count=1 2>/dev/null)"
    [ "$HIVE_MAGIC" = "regf" ] || die "$SRC_HIVE is not a valid regf hive"

    GOT_MBA_IN="$(sha256_of "$SRC_MBA")"
    GOT_MPSS_IN="$(sha256_of "$SRC_MPSS")"
    GOT_FSC_IN="$(sha256_of "$SRC_FSC")"
    [ "$GOT_MBA_IN" = "$EXP_MBA_SHA" ] || die "qcdsp1v28996.op3.mbn SHA mismatch: $GOT_MBA_IN"
    [ "$GOT_MPSS_IN" = "$EXP_MPSS_SHA" ] || die "qcdsp28996.op3.mbn SHA mismatch: $GOT_MPSS_IN"
    [ "$GOT_FSC_IN" = "$EXP_FSC_SHA" ] || die "bootmodem_fsc.zero4k SHA mismatch: $GOT_FSC_IN"

    EXP_FS1_SHA="$(sha256_of "$SRC_FS1")"
    EXP_FS2_SHA="$(sha256_of "$SRC_FS2")"
    EXP_FSG_SHA="$(sha256_of "$SRC_FSG")"
    EXP_HIVE_SHA="$(sha256_of "$SRC_HIVE")"

    mount_both_mode rw
    [ -f "$DST_HIVE" ] || die "Missing live $DST_HIVE on MainOS"
    assert_mainos_dpp_mountpoint_intact
    assert_plat_signature
    assert_plat_free_space

    # 1. Preserve original SYSTEM hive once (never overwrite backup on re-run)
    if [ ! -f "$BAK_HIVE" ]; then
        cp -p "$DST_HIVE" "$BAK_HIVE"
        sync
        echo "Created SYSTEM backup: $BAK_HIVE ($(sha256_of "$BAK_HIVE"))"
    else
        echo "Preserving existing SYSTEM backup: $BAK_HIVE ($(sha256_of "$BAK_HIVE"))"
    fi

    # 2. WOF-safe atomic staging of OP3 signed MBA & MPSS firmware on MainOS
    wof_safe_stage "$SRC_MBA" "$DST_MBA" "$EXP_MBA_SHA"
    wof_safe_stage "$SRC_MPSS" "$DST_MPSS" "$EXP_MPSS_SHA"

    # 3. Stage isolated EFS copies directly onto sda17 (PLAT = live Windows C:\DPP)
    #    MainOS\DPP mount-point reparse stub (Inode 40) is NEVER touched!
    stage_plat_file "$SRC_FS1" "$MNT_PLAT/bootmodem_fs1" "$EXP_FS1_SHA"
    stage_plat_file "$SRC_FS2" "$MNT_PLAT/bootmodem_fs2" "$EXP_FS2_SHA"
    stage_plat_file "$SRC_FSG" "$MNT_PLAT/bootmodem_fsg" "$EXP_FSG_SHA"
    stage_plat_file "$SRC_FSC" "$MNT_PLAT/bootmodem_fsc" "$EXP_FSC_SHA"

    # 4. Create RFS v1 MPSS directories cleanly on MainOS (verified benign; removed on rollback)
    mkdir -p "$RFS_MPSS_DIR/readonly" "$RFS_MPSS_DIR/readwrite" "$RFS_MPSS_DIR/shared" "$RFS_MPSS_DIR/ramdumps"

    # 5. Strict IN-PLACE overwrite of SYSTEM hive (preserves NTFS inode & Security Descriptor!)
    INODE_BEFORE="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    cat "$SRC_HIVE" > "$DST_HIVE"
    [ -e "$LOG1" ] && : > "$LOG1"
    [ -e "$LOG2" ] && : > "$LOG2"
    sync
    INODE_AFTER="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    [ "$INODE_BEFORE" = "$INODE_AFTER" ] || die "SYSTEM inode changed ($INODE_BEFORE -> $INODE_AFTER)!"

    unmount_all_clean

    # 6. Read-only remount SHA-256 + mount-point verification of BOTH MainOS & PLAT
    mount_both_mode ro
    assert_mainos_dpp_mountpoint_intact
    assert_plat_signature
    [ "$(sha256_of "$DST_MBA")" = "$EXP_MBA_SHA" ] || die "RO verify MBA mismatch"
    [ "$(sha256_of "$DST_MPSS")" = "$EXP_MPSS_SHA" ] || die "RO verify MPSS mismatch"
    [ "$(sha256_of "$MNT_PLAT/bootmodem_fs1")" = "$EXP_FS1_SHA" ] || die "RO verify PLAT bootmodem_fs1 mismatch"
    [ "$(sha256_of "$MNT_PLAT/bootmodem_fs2")" = "$EXP_FS2_SHA" ] || die "RO verify PLAT bootmodem_fs2 mismatch"
    [ "$(sha256_of "$MNT_PLAT/bootmodem_fsg")" = "$EXP_FSG_SHA" ] || die "RO verify PLAT bootmodem_fsg mismatch"
    [ "$(sha256_of "$MNT_PLAT/bootmodem_fsc")" = "$EXP_FSC_SHA" ] || die "RO verify PLAT bootmodem_fsc mismatch"
    [ "$(sha256_of "$DST_HIVE")" = "$EXP_HIVE_SHA" ] || die "RO verify SYSTEM mismatch"
    GOT_RO_INODE="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    [ "$GOT_RO_INODE" = "$INODE_BEFORE" ] || die "RO verify SYSTEM inode mismatch ($GOT_RO_INODE != $INODE_BEFORE)"
    if [ -e "$LOG1" ] && [ -s "$LOG1" ]; then die "SYSTEM.LOG1 not truncated"; fi
    if [ -e "$LOG2" ] && [ -s "$LOG2" ]; then die "SYSTEM.LOG2 not truncated"; fi

    unmount_all_clean
    trap - EXIT
    echo "MODEM_GPS_V2_STAGE_OK mba=$EXP_MBA_SHA mpss=$EXP_MPSS_SHA hive=$EXP_HIVE_SHA inode=$GOT_RO_INODE plat_efs=4/4 dpp_reparse=INTACT"
else
    # --rollback
    mount_both_mode rw
    assert_plat_signature
    [ -f "$BAK_HIVE" ] || die "Missing backup $BAK_HIVE; cannot rollback"
    EXP_BAK_SHA="$(sha256_of "$BAK_HIVE")"

    # 1. Restore stock MBA & MPSS MBNs on MainOS
    for dst in "$DST_MBA" "$DST_MPSS"; do
        bak="${dst}.bak_stock"
        if [ -e "$bak" ] || [ -L "$bak" ]; then
            rm -f "$dst"
            mv "$bak" "$dst"
            echo "Restored stock: $dst"
        fi
    done

    # 2. Remove RFS v1 MPSS dirs on MainOS
    if [ -d "$MNT_MAINOS/Program Files/Qualcomm/rfs" ]; then
        rm -rf "$MNT_MAINOS/Program Files/Qualcomm/rfs"
        rmdir "$MNT_MAINOS/Program Files/Qualcomm" 2>/dev/null || true
        echo "Removed MainOS Program Files/Qualcomm/rfs"
    fi

    # 3. Defensive v1 cleanup: if stale MainOS/DPP.bak_reparse exists, restore mount point
    if [ -e "$DPP_BAK" ] || [ -L "$DPP_BAK" ]; then
        if [ -d "$DPP_LINK" ] && [ ! -L "$DPP_LINK" ]; then
            rm -rf "$DPP_LINK"
        fi
        mv "$DPP_BAK" "$DPP_LINK"
        echo "Restored original MainOS\\DPP mount point from stale v1 backup"
    fi
    assert_mainos_dpp_mountpoint_intact

    # 4. Remove ONLY our 4 staged bootmodem_fs* files from PLAT (sda17); keep all stock PLAT & QCOM/BT.PROVISION!
    for f in bootmodem_fs1 bootmodem_fs2 bootmodem_fsg bootmodem_fsc; do
        rm -f "$MNT_PLAT/$f" "$MNT_PLAT/${f}.tmp_modem"
    done
    sync

    # 5. Restore SYSTEM hive IN-PLACE (preserves NTFS inode & Security Descriptor!)
    INODE_BEFORE="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    cat "$BAK_HIVE" > "$DST_HIVE"
    [ -e "$LOG1" ] && : > "$LOG1"
    [ -e "$LOG2" ] && : > "$LOG2"
    sync
    INODE_AFTER="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    [ "$INODE_BEFORE" = "$INODE_AFTER" ] || die "Rollback SYSTEM inode changed ($INODE_BEFORE -> $INODE_AFTER)!"
    rm -f "$BAK_HIVE"
    sync

    unmount_all_clean

    # 6. Read-only remount verification of BOTH MainOS & PLAT
    mount_both_mode ro
    assert_mainos_dpp_mountpoint_intact
    assert_plat_signature
    [ "$(sha256_of "$DST_HIVE")" = "$EXP_BAK_SHA" ] || die "Rollback RO verify SYSTEM mismatch"
    GOT_RO_INODE="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    [ "$GOT_RO_INODE" = "$INODE_BEFORE" ] || die "Rollback RO verify SYSTEM inode mismatch"
    [ ! -e "$BAK_HIVE" ] || die "SYSTEM backup still present after rollback"
    for f in bootmodem_fs1 bootmodem_fs2 bootmodem_fsg bootmodem_fsc; do
        [ ! -e "$MNT_PLAT/$f" ] || die "PLAT/$f still present after rollback"
    done

    unmount_all_clean
    trap - EXIT
    echo "MODEM_GPS_V2_ROLLBACK_OK hive=$EXP_BAK_SHA inode=$GOT_RO_INODE plat_efs=CLEAN dpp_reparse=INTACT"
fi
