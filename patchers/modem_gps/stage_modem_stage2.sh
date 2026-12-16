#!/sbin/sh
# stage_modem_stage2.sh — TWRP 3.7.0 POSIX /sbin/sh WOF-safe, NTFS-inode-safe,
# AccountProvSvc/SecMgr-safe & 100% EFS-SAFE stager for OnePlus 3 Cellular Stage-2
# (SIM / RILAdaptation / QcTftpSvc / LTE Network Modes / Voice Call CVD ACDBs).
#
# CRITICAL SAFETY GUARANTEES:
#   - NEVER opens, mounts, reads, or writes OP3 physical modemst1 (sdf1),
#     modemst2 (sdf2), fsg (sde7), fsc (sdf3), persist (sda2), or PLAT (sda17)!
#   - Touches ONLY MainOS (/dev/block/sda16).
#   - NEVER modifies MainOS\DPP (Inode 40, 0xA0000003 mount point -> sda17 PLAT);
#     strictly asserts MainOS\DPP symlink target stays intact before & after!
#   - Overwrites SYSTEM & SOFTWARE strictly IN-PLACE (cat >) to preserve NTFS
#     inodes and Security Descriptors, and truncates .LOG1/.LOG2 to 0 bytes.
#   - Stages the 3 voice-fixed ACDBs WOF-safely via .tmp + mv (preserving
#     .bak_pre_stage2 backups once).
#
# Usage (inside TWRP 3.7.0 after adb push to /tmp/modem_stage2/):
#   sh /tmp/modem_stage2/stage_modem_stage2.sh                # full Stage-2 (zero-churn SYSTEM.stage2 + SOFTWARE.stage2 + 3 voice ACDBs)
#   sh /tmp/modem_stage2/stage_modem_stage2.sh --with-etw     # full Stage-2 using SYSTEM.stage2_etw (adds OP3Cellular.etl Autologger)
#   sh /tmp/modem_stage2/stage_modem_stage2.sh --hives-only   # stage SYSTEM.stage2 + SOFTWARE.stage2 only
#   sh /tmp/modem_stage2/stage_modem_stage2.sh --hives-only --with-etw
#   sh /tmp/modem_stage2/stage_modem_stage2.sh --acdb-only    # stage 3 voice-fixed ACDBs only
#   sh /tmp/modem_stage2/stage_modem_stage2.sh --rollback     # restore all .pre_stage2 / .bak_pre_stage2 backups cleanly

set -eu

DO_HIVES=1
DO_ACDB=1
USE_ETW=0
MODE="stage"

while [ $# -gt 0 ]; do
    case "$1" in
        --with-etw)
            USE_ETW=1
            ;;
        --hives-only)
            DO_HIVES=1
            DO_ACDB=0
            ;;
        --acdb-only)
            DO_HIVES=0
            DO_ACDB=1
            ;;
        --rollback)
            MODE="rollback"
            ;;
        *)
            echo "Usage: $0 [--with-etw] [--hives-only | --acdb-only] [--rollback]" >&2
            exit 2
            ;;
    esac
    shift
done

MOCK_NO_MOUNT="${MOCK_NO_MOUNT:-0}"
SKIP_BY_NAME_CHECK="${SKIP_BY_NAME_CHECK:-0}"
DEV_MAINOS="${DEV_MAINOS:-/dev/block/sda16}"
MNT_MAINOS="${MNT_MAINOS:-/tmp/mainos_modem_stage2}"
STAGE_DIR="${STAGE_DIR:-/tmp/modem_stage2}"
MOUNT_NTFS="${MOUNT_NTFS:-/sbin/mount.ntfs}"
FSCK_NTFS="${FSCK_NTFS:-/sbin/fsck.ntfs}"

DPP_VOL_GUID="Volume{052c2aa5-0375-4a98-b0a2-1289c0f06209}"

EXP_HANDSET_SHA="729c4ebd5d538c41ea2df0a301b41cac357de62b71ba0d470ad2383ca1a20d7a"
EXP_SPEAKER_SHA="d8493f2dedcabf216c7b31afbd61ff81005adf0480b0a132c4651be4ba8f637c"
EXP_HEADSET_SHA="8fd92f5adfa235c24ccd265a909eff5b93c34d11130d13bae8bddbf0236b8c8e"

if [ "$USE_ETW" = "1" ]; then
    SRC_SYS="$STAGE_DIR/SYSTEM.stage2_etw"
else
    SRC_SYS="$STAGE_DIR/SYSTEM.stage2"
fi
SRC_SW="$STAGE_DIR/SOFTWARE.stage2"
SRC_HANDSET="$STAGE_DIR/Handset_cal_8996.acdb"
SRC_SPEAKER="$STAGE_DIR/Speaker_cal_8996.acdb"
SRC_HEADSET="$STAGE_DIR/Headset_cal_8996.acdb"

SYS32="$MNT_MAINOS/Windows/System32"
CFG_DIR="$SYS32/config"
DST_SYS="$CFG_DIR/SYSTEM"
BAK_SYS="$CFG_DIR/SYSTEM.pre_stage2"
SYS_LOG1="$CFG_DIR/SYSTEM.LOG1"
SYS_LOG2="$CFG_DIR/SYSTEM.LOG2"

DST_SW="$CFG_DIR/SOFTWARE"
BAK_SW="$CFG_DIR/SOFTWARE.pre_stage2"
SW_LOG1="$CFG_DIR/SOFTWARE.LOG1"
SW_LOG2="$CFG_DIR/SOFTWARE.LOG2"

DST_HANDSET="$SYS32/Handset_cal_8996.acdb"
DST_SPEAKER="$SYS32/Speaker_cal_8996.acdb"
DST_HEADSET="$SYS32/Headset_cal_8996.acdb"

DPP_LINK="$MNT_MAINOS/DPP"
DPP_BAK="$MNT_MAINOS/DPP.bak_reparse"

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

unmount_clean() {
    cd /
    sync
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        return 0
    fi
    if is_mnt_mounted "$MNT_MAINOS"; then
        umount "$MNT_MAINOS"
    fi
    if is_dev_mounted "$DEV_MAINOS"; then
        echo "ERROR: $DEV_MAINOS is still mounted in /proc/mounts" >&2
        grep "^$DEV_MAINOS[[:space:]]" /proc/mounts >&2 || true
        exit 1
    fi
}

mount_mainos() {
    mode="$1"
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        [ -d "$SYS32" ] && [ -d "$CFG_DIR" ] || die "MOCK_NO_MOUNT=1 requires $SYS32 and $CFG_DIR"
        return 0
    fi
    if [ "$SKIP_BY_NAME_CHECK" != "1" ]; then
        by_mainos="$(readlink /dev/block/bootdevice/by-name/MainOS 2>/dev/null || true)"
        [ "$by_mainos" = "$DEV_MAINOS" ] || die "MainOS symlink mismatch: got '$by_mainos', expected '$DEV_MAINOS'"
    fi
    mkdir -p "$MNT_MAINOS"
    if is_dev_mounted "$DEV_MAINOS"; then
        grep "^$DEV_MAINOS[[:space:]]" /proc/mounts >&2 || true
        die "$DEV_MAINOS already mounted; refusing double-mount"
    fi
    if [ "$mode" = "rw" ]; then
        "$FSCK_NTFS" -d "$DEV_MAINOS"
        "$MOUNT_NTFS" -o rw "$DEV_MAINOS" "$MNT_MAINOS"
    else
        "$MOUNT_NTFS" -o ro "$DEV_MAINOS" "$MNT_MAINOS"
    fi
}

assert_mainos_dpp_intact() {
    if [ -e "$DPP_BAK" ] || [ -L "$DPP_BAK" ]; then
        die "Stale $DPP_BAK found! Restore MainOS\\DPP mount point before Stage-2."
    fi
    if [ -d "$DPP_LINK" ] && [ ! -L "$DPP_LINK" ]; then
        die "MainOS\\DPP is a plain directory instead of 0xA0000003 mount point (AccountProvSvc/SecMgr C: lockdown hazard)!"
    fi
    [ -L "$DPP_LINK" ] || die "MainOS\\DPP mount-point symlink is missing!"
    dpp_tgt="$(readlink "$DPP_LINK" 2>/dev/null || true)"
    case "$dpp_tgt" in
        *"$DPP_VOL_GUID"*) : ;;
        *) die "MainOS\\DPP mount-point target unexpected: '$dpp_tgt' (expected *$DPP_VOL_GUID*)" ;;
    esac
}

wof_safe_stage_acdb() {
    src="$1"
    dst="$2"
    exp_sha="$3"
    bak="${dst}.bak_pre_stage2"
    tmp="${dst}.tmp_stage2"

    rm -f "$tmp"
    cp "$src" "$tmp"
    sync
    got_tmp="$(sha256_of "$tmp")"
    [ "$got_tmp" = "$exp_sha" ] || { rm -f "$tmp"; die "Temp SHA mismatch for $dst"; }

    if [ ! -e "$bak" ] && [ ! -L "$bak" ]; then
        if [ -e "$dst" ] || [ -L "$dst" ]; then
            mv "$dst" "$bak"
            echo "Preserved pre-Stage-2 ACDB: $bak"
        fi
    else
        rm -f "$dst"
    fi
    mv -f "$tmp" "$dst"
    sync
}

stage_hive_inplace() {
    src="$1"
    dst="$2"
    bak="$3"
    log1="$4"
    log2="$5"
    label="$6"

    [ -f "$dst" ] || die "Missing live $label hive: $dst"
    if [ ! -f "$bak" ]; then
        cp -p "$dst" "$bak"
        sync
        echo "Created $label backup: $bak ($(sha256_of "$bak"))"
    else
        echo "Preserving existing $label backup: $bak ($(sha256_of "$bak"))"
    fi

    in_before="$(ls -i "$dst" | awk '{print $1}')"
    cat "$src" > "$dst"
    [ -e "$log1" ] && : > "$log1"
    [ -e "$log2" ] && : > "$log2"
    sync
    in_after="$(ls -i "$dst" | awk '{print $1}')"
    [ "$in_before" = "$in_after" ] || die "$label inode changed ($in_before -> $in_after)!"
    eval "INODE_${label}=\"$in_before\""
}

restore_hive_inplace() {
    dst="$1"
    bak="$2"
    log1="$3"
    log2="$4"
    label="$5"

    if [ ! -f "$bak" ]; then
        eval "RESTORED_${label}=0"
        return 0
    fi
    exp_sha="$(sha256_of "$bak")"
    in_before="$(ls -i "$dst" | awk '{print $1}')"
    cat "$bak" > "$dst"
    [ -e "$log1" ] && : > "$log1"
    [ -e "$log2" ] && : > "$log2"
    sync
    in_after="$(ls -i "$dst" | awk '{print $1}')"
    [ "$in_before" = "$in_after" ] || die "Rollback $label inode changed ($in_before -> $in_after)!"
    rm -f "$bak"
    sync
    eval "RESTORED_${label}=1"
    eval "RB_SHA_${label}=\"$exp_sha\""
    eval "RB_INODE_${label}=\"$in_before\""
}

trap 'unmount_clean || true' EXIT

if [ "$MODE" = "stage" ]; then
    EXP_SYS_SHA="SKIP"
    EXP_SW_SHA="SKIP"

    if [ "$DO_HIVES" = "1" ]; then
        [ -f "$SRC_SYS" ] || die "Missing staged SYSTEM hive: $SRC_SYS"
        [ -f "$SRC_SW" ]  || die "Missing staged SOFTWARE hive: $SRC_SW"
        [ "$(dd if="$SRC_SYS" bs=4 count=1 2>/dev/null)" = "regf" ] || die "$SRC_SYS is not a valid regf hive"
        [ "$(dd if="$SRC_SW"  bs=4 count=1 2>/dev/null)" = "regf" ] || die "$SRC_SW is not a valid regf hive"
        EXP_SYS_SHA="$(sha256_of "$SRC_SYS")"
        EXP_SW_SHA="$(sha256_of "$SRC_SW")"
    fi

    if [ "$DO_ACDB" = "1" ]; then
        for f in "$SRC_HANDSET" "$SRC_SPEAKER" "$SRC_HEADSET"; do
            [ -f "$f" ] || die "Missing staged ACDB: $f"
        done
        [ "$(sha256_of "$SRC_HANDSET")" = "$EXP_HANDSET_SHA" ] || die "Handset_cal_8996.acdb SHA mismatch"
        [ "$(sha256_of "$SRC_SPEAKER")" = "$EXP_SPEAKER_SHA" ] || die "Speaker_cal_8996.acdb SHA mismatch"
        [ "$(sha256_of "$SRC_HEADSET")" = "$EXP_HEADSET_SHA" ] || die "Headset_cal_8996.acdb SHA mismatch"
    fi

    mount_mainos rw
    assert_mainos_dpp_intact

    INODE_SYSTEM="SKIP"
    INODE_SOFTWARE="SKIP"
    if [ "$DO_HIVES" = "1" ]; then
        stage_hive_inplace "$SRC_SYS" "$DST_SYS" "$BAK_SYS" "$SYS_LOG1" "$SYS_LOG2" "SYSTEM"
        stage_hive_inplace "$SRC_SW"  "$DST_SW"  "$BAK_SW"  "$SW_LOG1"  "$SW_LOG2"  "SOFTWARE"
    fi

    if [ "$DO_ACDB" = "1" ]; then
        wof_safe_stage_acdb "$SRC_HANDSET" "$DST_HANDSET" "$EXP_HANDSET_SHA"
        wof_safe_stage_acdb "$SRC_SPEAKER" "$DST_SPEAKER" "$EXP_SPEAKER_SHA"
        wof_safe_stage_acdb "$SRC_HEADSET" "$DST_HEADSET" "$EXP_HEADSET_SHA"
    fi

    unmount_clean

    # Read-only remount verification
    mount_mainos ro
    assert_mainos_dpp_intact

    if [ "$DO_HIVES" = "1" ]; then
        [ "$(sha256_of "$DST_SYS")" = "$EXP_SYS_SHA" ] || die "RO verify SYSTEM SHA mismatch"
        [ "$(sha256_of "$DST_SW")"  = "$EXP_SW_SHA" ]  || die "RO verify SOFTWARE SHA mismatch"
        [ "$(ls -i "$DST_SYS" | awk '{print $1}')" = "$INODE_SYSTEM" ] || die "RO verify SYSTEM inode mismatch"
        [ "$(ls -i "$DST_SW"  | awk '{print $1}')" = "$INODE_SOFTWARE" ] || die "RO verify SOFTWARE inode mismatch"
        if [ -e "$SYS_LOG1" ] && [ -s "$SYS_LOG1" ]; then die "SYSTEM.LOG1 not truncated"; fi
        if [ -e "$SYS_LOG2" ] && [ -s "$SYS_LOG2" ]; then die "SYSTEM.LOG2 not truncated"; fi
        if [ -e "$SW_LOG1" ]  && [ -s "$SW_LOG1" ];  then die "SOFTWARE.LOG1 not truncated"; fi
        if [ -e "$SW_LOG2" ]  && [ -s "$SW_LOG2" ];  then die "SOFTWARE.LOG2 not truncated"; fi
    fi

    if [ "$DO_ACDB" = "1" ]; then
        [ "$(sha256_of "$DST_HANDSET")" = "$EXP_HANDSET_SHA" ] || die "RO verify Handset_cal mismatch"
        [ "$(sha256_of "$DST_SPEAKER")" = "$EXP_SPEAKER_SHA" ] || die "RO verify Speaker_cal mismatch"
        [ "$(sha256_of "$DST_HEADSET")" = "$EXP_HEADSET_SHA" ] || die "RO verify Headset_cal mismatch"
    fi

    unmount_clean
    trap - EXIT
    echo "MODEM_STAGE2_OK hives=$DO_HIVES etw=$USE_ETW acdb=$DO_ACDB sys=$EXP_SYS_SHA sw=$EXP_SW_SHA sys_inode=$INODE_SYSTEM sw_inode=$INODE_SOFTWARE dpp_reparse=INTACT"
else
    # --rollback
    mount_mainos rw
    assert_mainos_dpp_intact

    RESTORED_SYSTEM=0
    RESTORED_SOFTWARE=0
    RB_SHA_SYSTEM="NONE"
    RB_SHA_SOFTWARE="NONE"
    RB_INODE_SYSTEM="NONE"
    RB_INODE_SOFTWARE="NONE"

    restore_hive_inplace "$DST_SYS" "$BAK_SYS" "$SYS_LOG1" "$SYS_LOG2" "SYSTEM"
    restore_hive_inplace "$DST_SW"  "$BAK_SW"  "$SW_LOG1"  "$SW_LOG2"  "SOFTWARE"

    ACDB_RESTORED=0
    for dst in "$DST_HANDSET" "$DST_SPEAKER" "$DST_HEADSET"; do
        bak="${dst}.bak_pre_stage2"
        if [ -e "$bak" ] || [ -L "$bak" ]; then
            rm -f "$dst"
            mv "$bak" "$dst"
            ACDB_RESTORED=$((ACDB_RESTORED + 1))
            echo "Restored ACDB: $dst"
        fi
    done
    sync

    [ "$RESTORED_SYSTEM" = "1" ] || [ "$RESTORED_SOFTWARE" = "1" ] || [ "$ACDB_RESTORED" -gt 0 ] || \
        die "No Stage-2 backups found on MainOS; nothing to roll back"

    unmount_clean

    mount_mainos ro
    assert_mainos_dpp_intact
    if [ "$RESTORED_SYSTEM" = "1" ]; then
        [ "$(sha256_of "$DST_SYS")" = "$RB_SHA_SYSTEM" ] || die "Rollback RO verify SYSTEM mismatch"
        [ "$(ls -i "$DST_SYS" | awk '{print $1}')" = "$RB_INODE_SYSTEM" ] || die "Rollback RO verify SYSTEM inode mismatch"
        [ ! -e "$BAK_SYS" ] || die "SYSTEM backup still present after rollback"
    fi
    if [ "$RESTORED_SOFTWARE" = "1" ]; then
        [ "$(sha256_of "$DST_SW")" = "$RB_SHA_SOFTWARE" ] || die "Rollback RO verify SOFTWARE mismatch"
        [ "$(ls -i "$DST_SW" | awk '{print $1}')" = "$RB_INODE_SOFTWARE" ] || die "Rollback RO verify SOFTWARE inode mismatch"
        [ ! -e "$BAK_SW" ] || die "SOFTWARE backup still present after rollback"
    fi
    for dst in "$DST_HANDSET" "$DST_SPEAKER" "$DST_HEADSET"; do
        [ ! -e "${dst}.bak_pre_stage2" ] || die "ACDB backup still present: ${dst}.bak_pre_stage2"
    done

    unmount_clean
    trap - EXIT
    echo "MODEM_STAGE2_ROLLBACK_OK sys=$RESTORED_SYSTEM sw=$RESTORED_SOFTWARE acdb=$ACDB_RESTORED dpp_reparse=INTACT"
fi
