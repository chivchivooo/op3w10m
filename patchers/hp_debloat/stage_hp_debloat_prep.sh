#!/sbin/sh
# stage_hp_debloat_prep.sh — TWRP staging & rollback helper for OP3 W10M HP debloat.
#
# Strict NTFS safety:
#   - SYSTEM and SOFTWARE hives are written strictly IN-PLACE (`cat >`) with inode
#     verification and .LOG1/.LOG2 truncation (preserving NTFS cluster allocation + ACLs).
#   - LayoutModification.xml is WOF-safely staged (backup once, copy .tmp, atomic mv).
#   - Optional StateRepository-Machine.srd fallback staging backs up once and clears
#     stale -wal/-shm sidecars.
#   - MainOS/DPP symlink GUID is asserted before and after every mount.
#
# Modes:
#   STAGE_MODE=enable   (default) Stage Device Portal enabled SYSTEM/SOFTWARE (+ optional layout/srd)
#   STAGE_MODE=disable            Stage post-debloat hardened SYSTEM/SOFTWARE (WebManagement Start=4)
#   STAGE_MODE=rollback           Restore pre-debloat SYSTEM/SOFTWARE/layout/srd from .pre_hp_debloat backups
#
# Environment overrides (also used by MOCK_NO_MOUNT=1 offline verification):
#   STAGE_DIR=/tmp/hp_debloat_stage
#   DEV16=/dev/block/sda16  MNT16=/tmp/m16_hp_debloat
#   DEV19=/dev/block/sda19  MNT19=/tmp/m19_hp_debloat
#   STAGE_LAYOUT=0|1        (default 1 if LayoutModification_op3_clean.xml exists in STAGE_DIR)
#   STAGE_SRD=0|1           (default 0; set 1 ONLY if fallback SRD pre-unlock is needed)
#   MOCK_NO_MOUNT=0|1       (default 0; 1 skips fsck/mount for offline test harness)
set -eu

STAGE_MODE="${STAGE_MODE:-enable}"
STAGE_DIR="${STAGE_DIR:-/tmp/hp_debloat_stage}"
DEV16="${DEV16:-/dev/block/sda16}"
DEV19="${DEV19:-/dev/block/sda19}"
MNT16="${MNT16:-/tmp/m16_hp_debloat}"
MNT19="${MNT19:-/tmp/m19_hp_debloat}"
DPP_GUID="Volume{052c2aa5-0375-4a98-b0a2-1289c0f06209}"
MOCK_NO_MOUNT="${MOCK_NO_MOUNT:-0}"
STAGE_LAYOUT="${STAGE_LAYOUT:-auto}"
STAGE_SRD="${STAGE_SRD:-0}"

EXP_SYS="${EXP_SYS:-}"
EXP_SW="${EXP_SW:-}"
EXP_LAYOUT="${EXP_LAYOUT:-}"
EXP_SRD="${EXP_SRD:-}"

MOUNTED_16=0
MOUNTED_19=0

die() { echo "ERR: $*" >&2; exit 1; }
sha_of() { sha256sum "$1" | awk '{print $1}'; }
size_of() { wc -c < "$1" | tr -d ' \t'; }

cleanup() {
    if [ "$MOCK_NO_MOUNT" = "0" ]; then
        cd /
        sync || true
        [ "$MOUNTED_19" = "1" ] && { umount "$MNT19" 2>/dev/null || true; }
        [ "$MOUNTED_16" = "1" ] && { umount "$MNT16" 2>/dev/null || true; }
    fi
}
trap cleanup EXIT

assert_dpp() {
    [ -L "$MNT16/DPP" ] || die "MainOS/DPP symlink missing!"
    tgt="$(readlink "$MNT16/DPP" 2>/dev/null || true)"
    case "$tgt" in
        *"$DPP_GUID"*) : ;;
        *) die "MainOS/DPP unexpected target: $tgt" ;;
    esac
}

mount_part() {
    dev="$1"; mnt="$2"; mode="$3"
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        [ -d "$mnt" ] || die "MOCK_NO_MOUNT: missing $mnt"
        return 0
    fi
    mkdir -p "$mnt"
    if [ "$mode" = "rw" ]; then
        /sbin/fsck.ntfs -d "$dev"
    fi
    /sbin/mount.ntfs -o "$mode" "$dev" "$mnt"
    [ "$dev" = "$DEV16" ] && MOUNTED_16=1
    [ "$dev" = "$DEV19" ] && MOUNTED_19=1
}

umount_part() {
    dev="$1"; mnt="$2"
    if [ "$MOCK_NO_MOUNT" = "1" ]; then
        return 0
    fi
    cd /
    sync
    umount "$mnt"
    [ "$dev" = "$DEV16" ] && MOUNTED_16=0
    [ "$dev" = "$DEV19" ] && MOUNTED_19=0
}

hive_inplace() {
    src="$1"; dst="$2"; bak="$3"; l1="$4"; l2="$5"; exp="$6"
    [ -f "$src" ] || die "missing hive input: $src"
    if [ -n "$exp" ]; then
        [ "$(sha_of "$src")" = "$exp" ] || die "hive input SHA mismatch: $src"
    fi
    [ "$(dd if="$src" bs=4 count=1 2>/dev/null)" = "regf" ] || die "bad regf magic: $src"
    [ -f "$dst" ] || die "missing target hive: $dst"
    sz_src="$(size_of "$src")"
    sz_dst="$(size_of "$dst")"
    [ "$sz_src" = "$sz_dst" ] || die "hive size mismatch (non-zero growth refused): src=$sz_src dst=$sz_dst"
    if [ ! -f "$bak" ]; then
        cp -p "$dst" "$bak"
        sync
        echo "HIVE_BAK: $bak"
    fi
    in_b="$(ls -i "$dst" | awk '{print $1}')"
    cat "$src" > "$dst"
    [ -e "$l1" ] && : > "$l1"
    [ -e "$l2" ] && : > "$l2"
    sync
    in_a="$(ls -i "$dst" | awk '{print $1}')"
    [ "$in_b" = "$in_a" ] || die "inode changed for $dst: $in_b -> $in_a"
    echo "HIVE_INPLACE_OK: $dst inode=$in_a size=$sz_src sha=$(sha_of "$dst")"
}

wof_stage() {
    src="$1"; dst="$2"; bak="$3"; exp="$4"
    tmp="${dst}.tmp_hp_debloat"
    [ -f "$src" ] || die "missing input: $src"
    if [ -n "$exp" ]; then
        [ "$(sha_of "$src")" = "$exp" ] || die "input SHA mismatch: $src"
    fi
    ( [ -e "$dst" ] || [ -L "$dst" ] ) || die "target missing: $dst"
    rm -f "$tmp"
    cp "$src" "$tmp"
    sync
    [ "$(sha_of "$tmp")" = "$(sha_of "$src")" ] || { rm -f "$tmp"; die "tmp SHA mismatch: $tmp"; }
    if [ ! -e "$bak" ] && [ ! -L "$bak" ]; then
        mv "$dst" "$bak"
        echo "WOF_BAK: $bak"
    else
        rm -f "$dst"
    fi
    mv -f "$tmp" "$dst"
    sync
    echo "WOF_STAGE_OK: $dst sha=$(sha_of "$dst")"
}

if [ "$MOCK_NO_MOUNT" = "0" ]; then
    grep -E "^($DEV16|$DEV19|/dev/block/sda17)[[:space:]]" /proc/mounts && die "partition already mounted"
fi

CFG="$MNT16/Windows/System32/config"
LAYOUT_DST="$MNT16/Windows/System32/Layouts/1/LayoutModification.xml"
SRD_DST="$MNT19/ProgramData/Microsoft/Windows/AppRepository/StateRepository-Machine.srd"

if [ "$STAGE_MODE" = "rollback" ]; then
    mount_part "$DEV16" "$MNT16" rw
    assert_dpp
    [ -f "$CFG/SYSTEM.pre_hp_debloat" ] && hive_inplace "$CFG/SYSTEM.pre_hp_debloat" "$CFG/SYSTEM" "$CFG/SYSTEM.pre_hp_debloat" "$CFG/SYSTEM.LOG1" "$CFG/SYSTEM.LOG2" ""
    [ -f "$CFG/SOFTWARE.pre_hp_debloat" ] && hive_inplace "$CFG/SOFTWARE.pre_hp_debloat" "$CFG/SOFTWARE" "$CFG/SOFTWARE.pre_hp_debloat" "$CFG/SOFTWARE.LOG1" "$CFG/SOFTWARE.LOG2" ""
    if [ -f "${LAYOUT_DST}.pre_hp_debloat" ]; then
        rm -f "$LAYOUT_DST"
        mv "${LAYOUT_DST}.pre_hp_debloat" "$LAYOUT_DST"
        echo "ROLLBACK_OK: $LAYOUT_DST"
    fi
    assert_dpp
    umount_part "$DEV16" "$MNT16"

    if [ "$STAGE_SRD" = "1" ]; then
        mount_part "$DEV19" "$MNT19" rw
        if [ -f "${SRD_DST}.pre_hp_debloat" ]; then
            in_b="$(ls -i "$SRD_DST" | awk '{print $1}')"
            cat "${SRD_DST}.pre_hp_debloat" > "$SRD_DST"
            [ -e "${SRD_DST}-wal" ] && : > "${SRD_DST}-wal"
            rm -f "${SRD_DST}-shm"
            sync
            in_a="$(ls -i "$SRD_DST" | awk '{print $1}')"
            [ "$in_b" = "$in_a" ] || die "SRD rollback inode changed: $in_b -> $in_a"
            echo "ROLLBACK_OK: $SRD_DST inode=$in_a"
        fi
        umount_part "$DEV19" "$MNT19"
    fi
    trap - EXIT
    echo "HP_DEBLOAT_ROLLBACK_OK"
    exit 0
fi

if [ "$STAGE_MODE" = "disable" ]; then
    mount_part "$DEV16" "$MNT16" rw
    assert_dpp
    SYS_SRC="$STAGE_DIR/SYSTEM.wdp_disabled"
    SW_SRC="$STAGE_DIR/SOFTWARE.wdp_disabled"
    hive_inplace "$SYS_SRC" "$CFG/SYSTEM"   "$CFG/SYSTEM.pre_hp_disable"   "$CFG/SYSTEM.LOG1"   "$CFG/SYSTEM.LOG2"   "$EXP_SYS"
    hive_inplace "$SW_SRC"  "$CFG/SOFTWARE" "$CFG/SOFTWARE.pre_hp_disable" "$CFG/SOFTWARE.LOG1" "$CFG/SOFTWARE.LOG2" "$EXP_SW"
    SYS_SHA="$(sha_of "$SYS_SRC")"
    SW_SHA="$(sha_of "$SW_SRC")"
    assert_dpp
    umount_part "$DEV16" "$MNT16"

    mount_part "$DEV16" "$MNT16" ro
    assert_dpp
    [ "$(sha_of "$CFG/SYSTEM")" = "$SYS_SHA" ] || die "RO verify disabled SYSTEM SHA mismatch"
    [ "$(sha_of "$CFG/SOFTWARE")" = "$SW_SHA" ] || die "RO verify disabled SOFTWARE SHA mismatch"
    [ ! -s "$CFG/SYSTEM.LOG1" ] && [ ! -s "$CFG/SYSTEM.LOG2" ] || die "SYSTEM logs not empty"
    [ ! -s "$CFG/SOFTWARE.LOG1" ] && [ ! -s "$CFG/SOFTWARE.LOG2" ] || die "SOFTWARE logs not empty"
    echo "RO_VERIFY_DISABLE_OK sys_ino=$(ls -i "$CFG/SYSTEM" | awk '{print $1}') sw_ino=$(ls -i "$CFG/SOFTWARE" | awk '{print $1}') dpp=INTACT"
    umount_part "$DEV16" "$MNT16"
    trap - EXIT
    echo "HP_DEBLOAT_DISABLE_OK"
    exit 0
fi

# STAGE_MODE = enable
mount_part "$DEV16" "$MNT16" rw
assert_dpp

SYS_SRC="$STAGE_DIR/SYSTEM.wdp_enabled"
SW_SRC="$STAGE_DIR/SOFTWARE.wdp_enabled"
LAYOUT_SRC="$STAGE_DIR/LayoutModification_op3_clean.xml"

hive_inplace "$SYS_SRC" "$CFG/SYSTEM"   "$CFG/SYSTEM.pre_hp_debloat"   "$CFG/SYSTEM.LOG1"   "$CFG/SYSTEM.LOG2"   "$EXP_SYS"
hive_inplace "$SW_SRC"  "$CFG/SOFTWARE" "$CFG/SOFTWARE.pre_hp_debloat" "$CFG/SOFTWARE.LOG1" "$CFG/SOFTWARE.LOG2" "$EXP_SW"

DO_LAYOUT=0
if [ "$STAGE_LAYOUT" = "1" ]; then
    DO_LAYOUT=1
elif [ "$STAGE_LAYOUT" = "auto" ] && [ -f "$LAYOUT_SRC" ]; then
    DO_LAYOUT=1
fi
if [ "$DO_LAYOUT" = "1" ]; then
    wof_stage "$LAYOUT_SRC" "$LAYOUT_DST" "${LAYOUT_DST}.pre_hp_debloat" "$EXP_LAYOUT"
fi

SYS_SHA="$(sha_of "$SYS_SRC")"
SW_SHA="$(sha_of "$SW_SRC")"
LAY_SHA=""
[ "$DO_LAYOUT" = "1" ] && LAY_SHA="$(sha_of "$LAYOUT_SRC")"

assert_dpp
umount_part "$DEV16" "$MNT16"

# RO remount verification on MainOS
mount_part "$DEV16" "$MNT16" ro
assert_dpp
[ "$(sha_of "$CFG/SYSTEM")" = "$SYS_SHA" ] || die "RO verify SYSTEM SHA mismatch"
[ "$(sha_of "$CFG/SOFTWARE")" = "$SW_SHA" ] || die "RO verify SOFTWARE SHA mismatch"
[ ! -s "$CFG/SYSTEM.LOG1" ] && [ ! -s "$CFG/SYSTEM.LOG2" ] || die "SYSTEM logs not empty"
[ ! -s "$CFG/SOFTWARE.LOG1" ] && [ ! -s "$CFG/SOFTWARE.LOG2" ] || die "SOFTWARE logs not empty"
if [ "$DO_LAYOUT" = "1" ]; then
    [ "$(sha_of "$LAYOUT_DST")" = "$LAY_SHA" ] || die "RO verify LayoutModification.xml SHA mismatch"
fi
echo "RO_VERIFY_MAINOS_OK sys_ino=$(ls -i "$CFG/SYSTEM" | awk '{print $1}') sw_ino=$(ls -i "$CFG/SOFTWARE" | awk '{print $1}') dpp=INTACT"
umount_part "$DEV16" "$MNT16"

# Stage unlocked StateRepository-Machine.srd on Data (sda19) strictly IN-PLACE
# (preserving original NTFS inode & Windows StateRepository DACL, truncating -wal, removing -shm)
if [ "$STAGE_SRD" = "1" ]; then
    SRD_SRC="$STAGE_DIR/StateRepository-Machine.hp_unlocked.srd"
    [ -f "$SRD_SRC" ] || die "STAGE_SRD=1 but missing $SRD_SRC"
    SRD_SHA="$(sha_of "$SRD_SRC")"
    [ -z "$EXP_SRD" ] || [ "$SRD_SHA" = "$EXP_SRD" ] || die "SRD input SHA mismatch"
    mount_part "$DEV19" "$MNT19" rw
    [ -f "$SRD_DST" ] || die "missing target SRD: $SRD_DST"
    if [ ! -f "${SRD_DST}.pre_hp_debloat" ]; then
        cp -p "$SRD_DST" "${SRD_DST}.pre_hp_debloat"
        sync
        echo "SRD_BAK: ${SRD_DST}.pre_hp_debloat"
    fi
    in_b="$(ls -i "$SRD_DST" | awk '{print $1}')"
    cat "$SRD_SRC" > "$SRD_DST"
    [ -e "${SRD_DST}-wal" ] && : > "${SRD_DST}-wal"
    rm -f "${SRD_DST}-shm"
    sync
    in_a="$(ls -i "$SRD_DST" | awk '{print $1}')"
    [ "$in_b" = "$in_a" ] || die "SRD inode changed: $in_b -> $in_a"
    umount_part "$DEV19" "$MNT19"

    mount_part "$DEV19" "$MNT19" ro
    [ "$(sha_of "$SRD_DST")" = "$SRD_SHA" ] || die "RO verify SRD SHA mismatch"
    [ ! -s "${SRD_DST}-wal" ] || die "SRD WAL not empty"
    [ ! -e "${SRD_DST}-shm" ] || die "SRD SHM sidecar still exists"
    echo "RO_VERIFY_SRD_OK inode=$in_a sha=$SRD_SHA"
    umount_part "$DEV19" "$MNT19"
fi

trap - EXIT
if [ "$MOCK_NO_MOUNT" = "0" ]; then
    grep -E 'sda16|sda17|sda19' /proc/mounts || echo "ALL_UNMOUNTED_CLEAN"
fi
echo "HP_DEBLOAT_STAGE_OK"
