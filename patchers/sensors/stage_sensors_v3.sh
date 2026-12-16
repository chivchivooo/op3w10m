#!/sbin/sh
# stage_sensors_v3.sh — TWRP 3.7.0 WOF-safe staging for OnePlus 3 SLPI Sensors v3 fix
#
# Stages ONLY C:\Windows\System32\qcSensorsDefaults.conf (v3, :version 0x00100003)
# onto MainOS (sda16). Zero SYSTEM/SOFTWARE hive edits are required because
# qcSensors8996.dll conf_init() (0x1000a48c) auto-upgrades SOFTWARE from
# ConfFile1_Version=0x00100002 (Run 111..115) or 0x00010001 (stock HP FFU).
#
# Usage (in TWRP 3.7.0 on OP3):
#   /sbin/sh /tmp/stage_sensors_v3.sh /tmp/qcSensorsDefaults.op3_v3.conf
#   /sbin/sh /tmp/stage_sensors_v3.sh --rollback
#
# Offline WSL verification:
#   MOCK_NO_MOUNT=1 MOCK_MNT=/tmp/mock_mainos sh stage_sensors_v3.sh qcSensorsDefaults.op3_v3.conf
#   MOCK_NO_MOUNT=1 MOCK_MNT=/tmp/mock_mainos sh stage_sensors_v3.sh --rollback

set -eu

EXPECTED_CONF_SHA256="67dbf8cc458554bfaa3aed8923fc01e292032be6b3fe51edd48a144988c9867f"
EXPECTED_SLPI_SHA256="49671fe1b3fa17e78fc0f99b7843da8c27010aedbb2acc21fd81a721e26d857b"

MOCK_NO_MOUNT="${MOCK_NO_MOUNT:-0}"
MAINOS_LINK="${MAINOS_LINK:-/dev/block/bootdevice/by-name/MainOS}"
PROC_MOUNTS="${PROC_MOUNTS:-/proc/mounts}"
MNT="${MOCK_MNT:-/tmp/mnt_mainos_sensors}"
MODE="stage"
SRC_CONF=""

if [ $# -lt 1 ]; then
    echo "Usage: $0 <path-to-qcSensorsDefaults.op3_v3.conf> | --rollback" >&2
    exit 2
fi

if [ "$1" = "--rollback" ]; then
    MODE="rollback"
else
    SRC_CONF="$1"
    if [ ! -f "$SRC_CONF" ]; then
        echo "ERROR: source conf not found: $SRC_CONF" >&2
        exit 1
    fi
fi

sha256_of() {
    sha256sum "$1" | cut -d' ' -f1
}

MOUNTED=0
TMP_CONF=""
cleanup() {
    if [ -n "$TMP_CONF" ] && [ -f "$TMP_CONF" ]; then
        rm -f "$TMP_CONF" 2>/dev/null || true
    fi
    if [ "$MOCK_NO_MOUNT" = "0" ] && [ "$MOUNTED" = "1" ]; then
        cd /
        umount "$MNT" 2>/dev/null || true
        MOUNTED=0
    fi
}
trap cleanup EXIT

DEV=""
if [ "$MOCK_NO_MOUNT" = "0" ]; then
    if [ ! -e "$MAINOS_LINK" ]; then
        echo "ERROR: MainOS symlink missing: $MAINOS_LINK" >&2
        exit 1
    fi
    DEV="$(readlink -f "$MAINOS_LINK")"
    case "$DEV" in
        /dev/block/sda16) ;;
        *)
            echo "ERROR: MainOS resolves to unexpected device '$DEV' (expected /dev/block/sda16)" >&2
            exit 1
            ;;
    esac
    if grep -q "^$DEV[[:space:]]" "$PROC_MOUNTS" 2>/dev/null; then
        echo "ERROR: $DEV is already mounted; unmount cleanly before running." >&2
        exit 1
    fi
    mkdir -p "$MNT"
    /sbin/fsck.ntfs -d "$DEV"
    /sbin/mount.ntfs -o rw "$DEV" "$MNT"
    MOUNTED=1
else
    if [ ! -d "$MNT/Windows/System32" ]; then
        echo "ERROR: MOCK_MNT missing Windows/System32: $MNT" >&2
        exit 1
    fi
fi

DST_DIR="$MNT/Windows/System32"
DST_CONF="$DST_DIR/qcSensorsDefaults.conf"
BAK_CONF="$DST_DIR/qcSensorsDefaults.conf.bak.r111"
TMP_CONF="$DST_DIR/qcSensorsDefaults.conf.tmp"
SLPI_BIN="$DST_DIR/qcslpi8996.mbn"

if [ ! -d "$DST_DIR" ]; then
    echo "ERROR: $DST_DIR not found on MainOS" >&2
    exit 1
fi

if [ "$MODE" = "stage" ]; then
    # Verify source conf SHA-256 before writing anything
    SRC_SHA="$(sha256_of "$SRC_CONF")"
    if [ "$SRC_SHA" != "$EXPECTED_CONF_SHA256" ]; then
        echo "ERROR: source conf SHA-256 mismatch: got $SRC_SHA expected $EXPECTED_CONF_SHA256" >&2
        exit 1
    fi

    # Preflight check: OP3 qcslpi8996.mbn must already be staged on MainOS
    if [ ! -f "$SLPI_BIN" ]; then
        echo "ERROR: $SLPI_BIN missing on MainOS (OP3 SLPI firmware required)" >&2
        exit 1
    fi
    SLPI_SHA="$(sha256_of "$SLPI_BIN")"
    if [ "$SLPI_SHA" != "$EXPECTED_SLPI_SHA256" ]; then
        echo "ERROR: $SLPI_BIN SHA-256 mismatch: got $SLPI_SHA expected $EXPECTED_SLPI_SHA256 (OP3 SLPI)" >&2
        exit 1
    fi

    # Stage into temp file, sync + verify SHA-256 before touching live file
    rm -f "$TMP_CONF"
    cp "$SRC_CONF" "$TMP_CONF"
    sync
    TMP_SHA="$(sha256_of "$TMP_CONF")"
    if [ "$TMP_SHA" != "$EXPECTED_CONF_SHA256" ]; then
        echo "ERROR: staged temp file SHA-256 mismatch: got $TMP_SHA expected $EXPECTED_CONF_SHA256" >&2
        exit 1
    fi

    # WOF-safe backup (mv preserves original MFT entry / WOF ADS; never overwrite existing backup)
    if [ -f "$DST_CONF" ]; then
        if [ ! -f "$BAK_CONF" ]; then
            mv "$DST_CONF" "$BAK_CONF"
            echo "Backed up previous conf -> $BAK_CONF"
        else
            rm -f "$DST_CONF"
            echo "Preserved existing backup $BAK_CONF; replacing $DST_CONF"
        fi
    fi

    # Atomic replace into final path
    mv -f "$TMP_CONF" "$DST_CONF"
    TMP_CONF=""
    sync

    # Verify via RO remount (never -o remount)
    if [ "$MOCK_NO_MOUNT" = "0" ]; then
        cd /
        umount "$MNT"
        MOUNTED=0
        /sbin/fsck.ntfs -d "$DEV"
        /sbin/mount.ntfs -o ro "$DEV" "$MNT"
        MOUNTED=1
    fi

    GOT_SHA="$(sha256_of "$DST_CONF")"
    if [ "$GOT_SHA" != "$EXPECTED_CONF_SHA256" ]; then
        echo "ERROR: RO verify failed! got $GOT_SHA expected $EXPECTED_CONF_SHA256" >&2
        exit 1
    fi
    echo "OK: staged qcSensorsDefaults.conf verified RO sha256=$GOT_SHA"
    echo "OK: preflight OP3 qcslpi8996.mbn verified sha256=$SLPI_SHA"
else
    # WOF-safe rollback: rm + mv preserves original MFT entry / WOF ADS without reading through ntfs-3g
    if [ ! -f "$BAK_CONF" ]; then
        echo "ERROR: backup file missing: $BAK_CONF" >&2
        exit 1
    fi
    BAK_SHA="$(sha256_of "$BAK_CONF")"
    rm -f "$DST_CONF"
    mv -f "$BAK_CONF" "$DST_CONF"
    sync

    if [ "$MOCK_NO_MOUNT" = "0" ]; then
        cd /
        umount "$MNT"
        MOUNTED=0
        /sbin/fsck.ntfs -d "$DEV"
        /sbin/mount.ntfs -o ro "$DEV" "$MNT"
        MOUNTED=1
    fi

    GOT_SHA="$(sha256_of "$DST_CONF")"
    if [ "$GOT_SHA" != "$BAK_SHA" ]; then
        echo "ERROR: rollback RO verify failed! got $GOT_SHA expected $BAK_SHA" >&2
        exit 1
    fi
    echo "OK: rolled back qcSensorsDefaults.conf via WOF-safe mv sha256=$GOT_SHA"
fi

if [ "$MOCK_NO_MOUNT" = "0" ] && [ "$MOUNTED" = "1" ]; then
    cd /
    umount "$MNT"
    MOUNTED=0
fi
trap - EXIT
echo "CLEAN_EXIT"
