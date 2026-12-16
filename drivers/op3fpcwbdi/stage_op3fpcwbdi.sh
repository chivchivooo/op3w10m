#!/sbin/sh
# stage_op3fpcwbdi.sh — TWRP 3.7.0 POSIX /sbin/sh WOF-safe & NTFS-inode-safe
# staging script for op3fpcwbdi.sys + patched SYSTEM hive on OnePlus 3 MainOS.
#
# Safety invariants enforced:
#  1. Strict ^$DEV[[:space:]] /proc/mounts matching (never prefix-matches sda16 vs sda1).
#  2. /sbin/fsck.ntfs -d before every RW mount; cd / before every umount.
#  3. WOF-safe atomic staging for op3fpcwbdi.sys: copy to .tmp -> sync -> sha256 verify -> mv
#     (replaces any WOF reparse stub cleanly without overwriting a compressed backing stream).
#  4. STRICT IN-PLACE NTFS write for SYSTEM hive: `cat "$SRC_HIVE" > "$DST_HIVE"`
#     and `: > SYSTEM.LOG1` / `: > SYSTEM.LOG2` — NEVER `mv` over SYSTEM so the NTFS
#     inode number and Windows Security Descriptor / ACLs are preserved 100%!
#  5. First-run backup of original SYSTEM -> SYSTEM.pre_op3fpcwbdi (never clobbered on re-run).
#  6. Verifies OP3-signed fpctzapp.mbn (ad17553f...) is already live on MainOS (or stages if SRC_TA set).
#  7. Full RO remount verification + `--driver-only` + `--rollback` + `MOCK_NO_MOUNT=1` test mode.
#
# Usage (inside TWRP 3.7.0 after `adb push` of op3fpcwbdi.sys [and SYSTEM.op3fpcwbdi] to /tmp/):
#   sh /tmp/stage_op3fpcwbdi.sh                 # full stage (op3fpcwbdi.sys + SYSTEM hive)
#   sh /tmp/stage_op3fpcwbdi.sh --driver-only   # WOF-safe upgrade of op3fpcwbdi.sys ONLY (zero SYSTEM hive touch)
#   sh /tmp/stage_op3fpcwbdi.sh --rollback      # restore SYSTEM.pre_op3fpcwbdi & remove op3fpcwbdi.sys

set -eu

MODE="stage"
if [ "${1:-}" = "--rollback" ]; then
    MODE="rollback"
elif [ "${1:-}" = "--driver-only" ]; then
    MODE="driver_only"
elif [ -n "${1:-}" ]; then
    echo "Usage: $0 [--driver-only | --rollback]" >&2
    exit 2
fi

MOCK_NO_MOUNT="${MOCK_NO_MOUNT:-0}"
DEV="${DEV:-/dev/block/sda16}"
MNT="${MNT:-/tmp/mainos_op3fpcwbdi}"
SRC_SYS="${SRC_SYS:-/tmp/op3fpcwbdi.sys}"
SRC_HIVE="${SRC_HIVE:-/tmp/SYSTEM.op3fpcwbdi}"
SRC_TA="${SRC_TA:-}"
EXPECTED_TA_SHA="ad17553fd47e3d00d848b8073f18679ee99537f7827db69f7e44a691665ff53c"

DRV_DIR="$MNT/Windows/System32/Drivers"
CFG_DIR="$MNT/Windows/System32/config"
TZ_DIR="$MNT/Windows/System32/TzApps"
DST_SYS="$DRV_DIR/op3fpcwbdi.sys"
DST_HIVE="$CFG_DIR/SYSTEM"
BAK_HIVE="$CFG_DIR/SYSTEM.pre_op3fpcwbdi"
DST_TA="$TZ_DIR/fpctzapp.mbn"
LOG1="$CFG_DIR/SYSTEM.LOG1"
LOG2="$CFG_DIR/SYSTEM.LOG2"

sha256_of() {
    sha256sum "$1" | awk '{print $1}'
}

is_dev_mounted() {
    grep -q "^$DEV[[:space:]]" /proc/mounts 2>/dev/null
}

is_mnt_mounted() {
    grep -q "[[:space:]]$MNT[[:space:]]" /proc/mounts 2>/dev/null
}

unmount_clean() {
    cd /
    sync
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        return 0
    fi
    if is_mnt_mounted; then
        umount "$MNT"
    fi
    if is_dev_mounted; then
        echo "ERROR: $DEV is still mounted elsewhere in /proc/mounts" >&2
        grep "^$DEV[[:space:]]" /proc/mounts >&2 || true
        exit 1
    fi
}

mount_ntfs_mode() {
    mode="$1"
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        [ -d "$DRV_DIR" ] && [ -d "$CFG_DIR" ] || {
            echo "ERROR: MOCK_NO_MOUNT=1 requires pre-created $DRV_DIR and $CFG_DIR" >&2
            exit 1
        }
        return 0
    fi
    mkdir -p "$MNT"
    if is_dev_mounted; then
        echo "ERROR: $DEV is already mounted; refusing double-mount:" >&2
        grep "^$DEV[[:space:]]" /proc/mounts >&2 || true
        exit 1
    fi
    if [ "$mode" = "rw" ]; then
        /sbin/fsck.ntfs -d "$DEV"
        /sbin/mount.ntfs -o rw "$DEV" "$MNT"
    else
        /sbin/mount.ntfs -o ro "$DEV" "$MNT"
    fi
}

stage_file_wof_safe() {
    src="$1"
    dst="$2"
    tmp="$3"
    exp_sha="$(sha256_of "$src")"
    rm -f "$tmp"
    cp "$src" "$tmp"
    sync
    got_tmp="$(sha256_of "$tmp")"
    [ "$got_tmp" = "$exp_sha" ] || { rm -f "$tmp"; echo "ERROR: .tmp SHA mismatch for $dst" >&2; exit 1; }
    mv -f "$tmp" "$dst"
    sync
}

trap 'unmount_clean || true' EXIT

if [ "$MODE" = "stage" ]; then
    [ -f "$SRC_SYS" ] || { echo "ERROR: Missing $SRC_SYS" >&2; exit 1; }
    [ -f "$SRC_HIVE" ] || { echo "ERROR: Missing $SRC_HIVE" >&2; exit 1; }

    HIVE_MAGIC="$(dd if="$SRC_HIVE" bs=4 count=1 2>/dev/null)"
    [ "$HIVE_MAGIC" = "regf" ] || { echo "ERROR: $SRC_HIVE is not a valid regf hive" >&2; exit 1; }

    EXP_SYS_SHA="$(sha256_of "$SRC_SYS")"
    EXP_HIVE_SHA="$(sha256_of "$SRC_HIVE")"
    echo "Staging op3fpcwbdi.sys (sha256=$EXP_SYS_SHA)"
    echo "Staging SYSTEM hive    (sha256=$EXP_HIVE_SHA)"

    mount_ntfs_mode rw

    [ -d "$DRV_DIR" ] || { echo "ERROR: Missing $DRV_DIR on MainOS" >&2; exit 1; }
    [ -f "$DST_HIVE" ] || { echo "ERROR: Missing existing $DST_HIVE on MainOS" >&2; exit 1; }

    # Optional: stage OP3-signed fpctzapp.mbn if SRC_TA provided, otherwise check existing
    if [ -n "$SRC_TA" ]; then
        [ -f "$SRC_TA" ] || { echo "ERROR: Missing SRC_TA=$SRC_TA" >&2; exit 1; }
        mkdir -p "$TZ_DIR"
        stage_file_wof_safe "$SRC_TA" "$DST_TA" "$TZ_DIR/.fpctzapp.mbn.tmp"
    elif [ -f "$DST_TA" ]; then
        CUR_TA_SHA="$(sha256_of "$DST_TA")"
        if [ "$CUR_TA_SHA" = "$EXPECTED_TA_SHA" ]; then
            echo "Verified live OP3 fpctzapp.mbn already on MainOS (sha256=$CUR_TA_SHA)"
        else
            echo "WARN: Existing $DST_TA has sha256=$CUR_TA_SHA (expected OP3 $EXPECTED_TA_SHA)" >&2
        fi
    fi

    # 1. Preserve original SYSTEM hive once (never overwrite an existing backup on re-run)
    if [ ! -f "$BAK_HIVE" ]; then
        cp -p "$DST_HIVE" "$BAK_HIVE"
        sync
        echo "Created backup $BAK_HIVE (sha256=$(sha256_of "$BAK_HIVE"))"
    else
        echo "Preserving existing backup $BAK_HIVE (sha256=$(sha256_of "$BAK_HIVE"))"
    fi

    # 2. WOF-safe atomic staging of op3fpcwbdi.sys
    stage_file_wof_safe "$SRC_SYS" "$DST_SYS" "$DRV_DIR/.op3fpcwbdi.sys.tmp"

    # 3. Strict IN-PLACE overwrite of SYSTEM hive (preserves NTFS inode & Security Descriptor!)
    INODE_BEFORE="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    cat "$SRC_HIVE" > "$DST_HIVE"
    [ -e "$LOG1" ] && : > "$LOG1"
    [ -e "$LOG2" ] && : > "$LOG2"
    sync
    INODE_AFTER="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    [ "$INODE_BEFORE" = "$INODE_AFTER" ] || {
        echo "ERROR: SYSTEM inode changed ($INODE_BEFORE -> $INODE_AFTER)!" >&2
        exit 1
    }

    unmount_clean

    # 4. Read-only remount verification
    mount_ntfs_mode ro
    GOT_SYS_SHA="$(sha256_of "$DST_SYS")"
    GOT_HIVE_SHA="$(sha256_of "$DST_HIVE")"
    [ "$GOT_SYS_SHA" = "$EXP_SYS_SHA" ] || { echo "ERROR: RO verify op3fpcwbdi.sys mismatch" >&2; exit 1; }
    [ "$GOT_HIVE_SHA" = "$EXP_HIVE_SHA" ] || { echo "ERROR: RO verify SYSTEM mismatch" >&2; exit 1; }
    if [ -e "$LOG1" ] && [ -s "$LOG1" ]; then echo "ERROR: SYSTEM.LOG1 not truncated" >&2; exit 1; fi
    if [ -e "$LOG2" ] && [ -s "$LOG2" ]; then echo "ERROR: SYSTEM.LOG2 not truncated" >&2; exit 1; fi
    if [ -n "$SRC_TA" ]; then
        GOT_TA_SHA="$(sha256_of "$DST_TA")"
        [ "$GOT_TA_SHA" = "$(sha256_of "$SRC_TA")" ] || { echo "ERROR: RO verify fpctzapp.mbn mismatch" >&2; exit 1; }
    fi

    unmount_clean
    trap - EXIT
    echo "OP3FPCWBDI_STAGE_OK sys=$GOT_SYS_SHA hive=$GOT_HIVE_SHA inode=$INODE_AFTER"

elif [ "$MODE" = "driver_only" ]; then
    [ -f "$SRC_SYS" ] || { echo "ERROR: Missing $SRC_SYS" >&2; exit 1; }
    EXP_SYS_SHA="$(sha256_of "$SRC_SYS")"
    echo "Upgrading op3fpcwbdi.sys only (sha256=$EXP_SYS_SHA; zero SYSTEM hive modification)"

    mount_ntfs_mode rw
    [ -d "$DRV_DIR" ] || { echo "ERROR: Missing $DRV_DIR on MainOS" >&2; exit 1; }
    stage_file_wof_safe "$SRC_SYS" "$DST_SYS" "$DRV_DIR/.op3fpcwbdi.sys.tmp"
    unmount_clean

    mount_ntfs_mode ro
    GOT_SYS_SHA="$(sha256_of "$DST_SYS")"
    [ "$GOT_SYS_SHA" = "$EXP_SYS_SHA" ] || { echo "ERROR: RO verify op3fpcwbdi.sys mismatch" >&2; exit 1; }

    unmount_clean
    trap - EXIT
    echo "OP3FPCWBDI_DRIVER_ONLY_OK sys=$GOT_SYS_SHA"

else
    # --rollback
    mount_ntfs_mode rw
    [ -f "$BAK_HIVE" ] || { echo "ERROR: Missing backup $BAK_HIVE; cannot rollback" >&2; exit 1; }
    EXP_BAK_SHA="$(sha256_of "$BAK_HIVE")"

    INODE_BEFORE="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    cat "$BAK_HIVE" > "$DST_HIVE"
    [ -e "$LOG1" ] && : > "$LOG1"
    [ -e "$LOG2" ] && : > "$LOG2"
    rm -f "$DST_SYS"
    sync
    INODE_AFTER="$(ls -i "$DST_HIVE" | awk '{print $1}')"
    [ "$INODE_BEFORE" = "$INODE_AFTER" ] || {
        echo "ERROR: Rollback SYSTEM inode changed ($INODE_BEFORE -> $INODE_AFTER)!" >&2
        exit 1
    }

    unmount_clean

    mount_ntfs_mode ro
    GOT_HIVE_SHA="$(sha256_of "$DST_HIVE")"
    [ "$GOT_HIVE_SHA" = "$EXP_BAK_SHA" ] || { echo "ERROR: Rollback RO verify SYSTEM mismatch" >&2; exit 1; }
    [ ! -e "$DST_SYS" ] || { echo "ERROR: op3fpcwbdi.sys still present after rollback" >&2; exit 1; }

    unmount_clean
    trap - EXIT
    echo "OP3FPCWBDI_ROLLBACK_OK hive=$GOT_HIVE_SHA inode=$INODE_AFTER"
fi
