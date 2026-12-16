#!/sbin/sh
set -eu

# TWRP WOF-safe stager for qcpmic8996.pmi8994_sid2.sys (PMI8994 pm_int base_slave_id 0 -> 2).
# Usage:
#   sh /tmp/stage_qcpmic_sid2.sh              # install patched driver (preserves .bak_stock)
#   sh /tmp/stage_qcpmic_sid2.sh --rollback   # restore .bak_stock cleanly
# Offline mock test:
#   MOCK_NO_MOUNT=1 MNT=/tmp/mock_mainos SRC=/path/to/qcpmic8996.pmi8994_sid2.sys sh stage_qcpmic_sid2.sh

EXP_PATCHED="bd54f0b24aaa60086337a3a6c6759bb99d126ae62ba5216add6e55eaa51f0a65"
DEV="${DEV:-/dev/block/sda16}"
MNT="${MNT:-/tmp/m16_qcpmic_sid2}"
SRC="${SRC:-/tmp/qcpmic8996.pmi8994_sid2.sys}"
MOCK_NO_MOUNT="${MOCK_NO_MOUNT:-0}"

MODE="install"
if [ "${1:-}" = "--rollback" ]; then
    MODE="rollback"
elif [ -n "${1:-}" ]; then
    echo "Usage: $0 [--rollback]" >&2
    exit 2
fi

MOUNTED=0
cleanup() {
    if [ "$MOUNTED" = "1" ] && [ "$MOCK_NO_MOUNT" != "1" ]; then
        cd /
        sync
        umount "$MNT" 2>/dev/null || true
        MOUNTED=0
    fi
}
trap cleanup EXIT

sha_of() {
    sha256sum "$1" | cut -d ' ' -f1
}

mount_rw() {
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        [ -d "$MNT/Windows/System32/Drivers" ] || { echo "MOCK MNT missing Windows/System32/Drivers: $MNT" >&2; exit 1; }
        return 0
    fi
    if grep -q "$DEV" /proc/mounts; then
        echo "ERR: $DEV already mounted" >&2
        exit 1
    fi
    mkdir -p "$MNT"
    /sbin/fsck.ntfs -d "$DEV"
    /sbin/mount.ntfs -o rw "$DEV" "$MNT"
    MOUNTED=1
}

remount_ro() {
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        return 0
    fi
    cd /
    sync
    umount "$MNT"
    MOUNTED=0
    /sbin/mount.ntfs -o ro "$DEV" "$MNT"
    MOUNTED=1
}

unmount_final() {
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        echo "MOCK_UNMOUNT_CLEAN"
        return 0
    fi
    cd /
    sync
    umount "$MNT"
    MOUNTED=0
    trap - EXIT
    grep -E 'sda16|sda19' /proc/mounts || echo "BOTH_UNMOUNTED_CLEAN"
}

DST="$MNT/Windows/System32/Drivers/qcpmic8996.sys"
BAK="${DST}.bak_stock"
TMP="${DST}.tmp_sid2"

if [ "$MODE" = "rollback" ]; then
    mount_rw
    [ -e "$BAK" ] || { echo "ERR: backup not found: $BAK" >&2; exit 1; }
    BAK_SHA="$(sha_of "$BAK")"
    rm -f "$TMP" "$DST"
    mv "$BAK" "$DST"
    sync

    remount_ro
    [ -e "$DST" ] || { echo "ERR: restored file missing after RO remount" >&2; exit 1; }
    [ ! -e "$BAK" ] || { echo "ERR: backup still exists after rollback" >&2; exit 1; }
    GOT_SHA="$(sha_of "$DST")"
    [ "$GOT_SHA" = "$BAK_SHA" ] || { echo "ERR: RO rollback SHA mismatch: got=$GOT_SHA exp=$BAK_SHA" >&2; exit 1; }
    ls -li "$DST"
    echo "ROLLBACK_SHA=$GOT_SHA"

    unmount_final
    echo "QCPMIC_SID2_ROLLBACK_RO_VERIFIED_PASS"
    exit 0
fi

# Install mode
[ -f "$SRC" ] || { echo "ERR: source binary not found: $SRC" >&2; exit 1; }
SRC_SHA="$(sha_of "$SRC")"
[ "$SRC_SHA" = "$EXP_PATCHED" ] || { echo "ERR: SRC SHA mismatch: got=$SRC_SHA exp=$EXP_PATCHED" >&2; exit 1; }

mount_rw
[ -d "$MNT/Windows/System32/Drivers" ] || { echo "ERR: missing Windows/System32/Drivers" >&2; exit 1; }
[ -e "$DST" ] || { echo "ERR: target driver missing: $DST" >&2; exit 1; }

# WOF-safe atomic replacement: write fresh uncompressed temp file, verify SHA, preserve .bak_stock, mv into place
rm -f "$TMP"
cp "$SRC" "$TMP"
sync
TMP_SHA="$(sha_of "$TMP")"
[ "$TMP_SHA" = "$EXP_PATCHED" ] || { rm -f "$TMP"; echo "ERR: TMP SHA mismatch: $TMP_SHA" >&2; exit 1; }

if [ ! -e "$BAK" ]; then
    mv "$DST" "$BAK"
    echo "BACKED_UP: $BAK"
else
    echo "PRESERVED_EXISTING_BACKUP: $BAK"
    rm -f "$DST"
fi

mv "$TMP" "$DST"
sync

remount_ro
GOT_SHA="$(sha_of "$DST")"
[ "$GOT_SHA" = "$EXP_PATCHED" ] || { echo "ERR: RO VERIFY FAIL: got=$GOT_SHA exp=$EXP_PATCHED" >&2; exit 1; }
[ -e "$BAK" ] || { echo "ERR: RO VERIFY FAIL: missing $BAK" >&2; exit 1; }
ls -li "${DST}"*
sha256sum "$DST" "$BAK"

unmount_final
echo "QCPMIC_SID2_RO_VERIFIED_PASS"
