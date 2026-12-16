#!/sbin/sh
# stage_op3batt.sh — TWRP 3.7.0 POSIX /sbin/sh WOF-safe & NTFS-inode-safe
# staging script for op3batt.sys + patched SYSTEM hive on OnePlus 3 MainOS.
#
# Safety invariants enforced:
#  1. Strict ^$DEV[[:space:]] /proc/mounts matching (never prefix-matches sda16 vs sda1).
#  2. /sbin/fsck.ntfs -d before every RW mount; cd / before every umount.
#  3. WOF-safe atomic staging for op3batt.sys: copy to .tmp -> sync -> sha256 verify -> mv
#     (replaces any WOF reparse stub cleanly without overwriting a compressed backing stream).
#  4. STRICT IN-PLACE NTFS write for SYSTEM hive: `cat "$SRC_HIVE" > "$DST_HIVE"`
#     and `: > SYSTEM.LOG1` / `: > SYSTEM.LOG2` — NEVER `mv` over SYSTEM so the NTFS
#     inode number and Windows Security Descriptor / ACLs are preserved 100%!
#  5. First-run backup of original SYSTEM -> SYSTEM.pre_op3batt (never clobbered on re-run).
#  6. Full RO remount verification + `--rollback` support + `MOCK_NO_MOUNT=1` offline test mode.
#
# Usage (inside TWRP 3.7.0 after `adb push` of op3batt.sys [and SYSTEM.op3batt] to /tmp/):
#   sh /tmp/stage_op3batt.sh                 # full stage (op3batt.sys + SYSTEM hive)
#   sh /tmp/stage_op3batt.sh --driver-only   # WOF-safe upgrade of op3batt.sys ONLY (zero SYSTEM hive touch)
#   sh /tmp/stage_op3batt.sh --rollback      # restore SYSTEM.pre_op3batt & remove op3batt.sys
#
# Optional env overrides (used for MOCK_NO_MOUNT=1 offline testing):
#   SRC_SYS=/tmp/op3batt.sys
#   SRC_HIVE=/tmp/SYSTEM.op3batt
#   MNT=/tmp/mainos_op3batt
#   DEV=/dev/block/sda16
#   MOCK_NO_MOUNT=1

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
MNT="${MNT:-/tmp/mainos_op3batt}"
SRC_SYS="${SRC_SYS:-/tmp/op3batt.sys}"
SRC_HIVE="${SRC_HIVE:-/tmp/SYSTEM.op3batt}"

DRV_DIR="$MNT/Windows/System32/Drivers"
CFG_DIR="$MNT/Windows/System32/config"
DST_SYS="$DRV_DIR/op3batt.sys"
DST_HIVE="$CFG_DIR/SYSTEM"
BAK_HIVE="$CFG_DIR/SYSTEM.pre_op3batt"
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

trap 'unmount_clean || true' EXIT

if [ "$MODE" = "stage" ]; then
    [ -f "$SRC_SYS" ] || { echo "ERROR: Missing $SRC_SYS" >&2; exit 1; }
    [ -f "$SRC_HIVE" ] || { echo "ERROR: Missing $SRC_HIVE" >&2; exit 1; }

    # Verify regf magic on incoming SYSTEM hive before mounting RW
    HIVE_MAGIC="$(dd if="$SRC_HIVE" bs=4 count=1 2>/dev/null)"
    [ "$HIVE_MAGIC" = "regf" ] || { echo "ERROR: $SRC_HIVE is not a valid regf hive" >&2; exit 1; }

    EXP_SYS_SHA="$(sha256_of "$SRC_SYS")"
    EXP_HIVE_SHA="$(sha256_of "$SRC_HIVE")"
    echo "Staging op3batt.sys (sha256=$EXP_SYS_SHA)"
    echo "Staging SYSTEM hive (sha256=$EXP_HIVE_SHA)"

    mount_ntfs_mode rw

    [ -d "$DRV_DIR" ] || { echo "ERROR: Missing $DRV_DIR on MainOS" >&2; exit 1; }
    [ -f "$DST_HIVE" ] || { echo "ERROR: Missing existing $DST_HIVE on MainOS" >&2; exit 1; }

    # 1. Preserve original SYSTEM hive once (never overwrite an existing backup on re-run)
    if [ ! -f "$BAK_HIVE" ]; then
        cp -p "$DST_HIVE" "$BAK_HIVE"
        sync
        echo "Created backup $BAK_HIVE (sha256=$(sha256_of "$BAK_HIVE"))"
    else
        echo "Preserving existing backup $BAK_HIVE (sha256=$(sha256_of "$BAK_HIVE"))"
    fi

    # 2. WOF-safe atomic staging of op3batt.sys
    TMP_SYS="$DRV_DIR/.op3batt.sys.tmp"
    rm -f "$TMP_SYS"
    cp "$SRC_SYS" "$TMP_SYS"
    sync
    TMP_SHA="$(sha256_of "$TMP_SYS")"
    [ "$TMP_SHA" = "$EXP_SYS_SHA" ] || { rm -f "$TMP_SYS"; echo "ERROR: .tmp SHA mismatch" >&2; exit 1; }
    mv -f "$TMP_SYS" "$DST_SYS"
    sync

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
    [ "$GOT_SYS_SHA" = "$EXP_SYS_SHA" ] || { echo "ERROR: RO verify op3batt.sys mismatch" >&2; exit 1; }
    [ "$GOT_HIVE_SHA" = "$EXP_HIVE_SHA" ] || { echo "ERROR: RO verify SYSTEM mismatch" >&2; exit 1; }
    if [ -e "$LOG1" ] && [ -s "$LOG1" ]; then echo "ERROR: SYSTEM.LOG1 not truncated" >&2; exit 1; fi
    if [ -e "$LOG2" ] && [ -s "$LOG2" ]; then echo "ERROR: SYSTEM.LOG2 not truncated" >&2; exit 1; fi

    unmount_clean
    trap - EXIT
    echo "OP3BATT_STAGE_OK sys=$GOT_SYS_SHA hive=$GOT_HIVE_SHA inode=$INODE_AFTER"

elif [ "$MODE" = "driver_only" ]; then
    [ -f "$SRC_SYS" ] || { echo "ERROR: Missing $SRC_SYS" >&2; exit 1; }
    EXP_SYS_SHA="$(sha256_of "$SRC_SYS")"
    echo "Upgrading op3batt.sys only (sha256=$EXP_SYS_SHA; zero SYSTEM hive modification)"

    mount_ntfs_mode rw
    [ -d "$DRV_DIR" ] || { echo "ERROR: Missing $DRV_DIR on MainOS" >&2; exit 1; }

    TMP_SYS="$DRV_DIR/.op3batt.sys.tmp"
    rm -f "$TMP_SYS"
    cp "$SRC_SYS" "$TMP_SYS"
    sync
    TMP_SHA="$(sha256_of "$TMP_SYS")"
    [ "$TMP_SHA" = "$EXP_SYS_SHA" ] || { rm -f "$TMP_SYS"; echo "ERROR: .tmp SHA mismatch" >&2; exit 1; }
    mv -f "$TMP_SYS" "$DST_SYS"
    sync

    unmount_clean

    mount_ntfs_mode ro
    GOT_SYS_SHA="$(sha256_of "$DST_SYS")"
    [ "$GOT_SYS_SHA" = "$EXP_SYS_SHA" ] || { echo "ERROR: RO verify op3batt.sys mismatch" >&2; exit 1; }

    unmount_clean
    trap - EXIT
    echo "OP3BATT_DRIVER_ONLY_OK sys=$GOT_SYS_SHA"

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
    [ ! -e "$DST_SYS" ] || { echo "ERROR: op3batt.sys still present after rollback" >&2; exit 1; }

    unmount_clean
    trap - EXIT
    echo "OP3BATT_ROLLBACK_OK hive=$GOT_HIVE_SHA inode=$INODE_AFTER"
fi
