#!/system/bin/sh
# WOF-safe staging script for patched OnePlus 3 Bluetooth nvm_tlv_3.2.bin
# Run inside TWRP with MainOS (sda16) mounted at /mnt/mainos (NEVER overwrites WOF file in-place!).
#
# Generate your device's patched file first on host using:
#   python patch_bt_nvm_bdaddr.py --input nvm_tlv_3.2.bin --output nvm_tlv_3.2.op3.bin --mac 00:11:22:33:44:55
#
# Usage:
#   sh /tmp/stage_bt_nvm_bdaddr.sh [/mnt/mainos]            # stage /tmp/nvm_tlv_3.2.op3.bin
#   sh /tmp/stage_bt_nvm_bdaddr.sh [/mnt/mainos] --rollback # restore stock nvm_tlv_3.2.bin.bak_stock
set -eu

MNT="${1:-/mnt/mainos}"
MODE="${2:-stage}"
DRV="$MNT/Windows/System32/Drivers"
DST="$DRV/nvm_tlv_3.2.bin"
BAK="$DRV/nvm_tlv_3.2.bin.bak_stock"
SRC="${SRC_NVM:-/tmp/nvm_tlv_3.2.op3.bin}"
EXPECTED_SHA256="${EXPECTED_SHA256:-}"

if [ "$MODE" = "--rollback" ]; then
    [ -f "$BAK" ] || { echo "ERROR: backup $BAK missing"; exit 1; }
    mv -f "$BAK" "$DST"
    sync
    sha256sum "$DST"
    echo "ROLLBACK_OK"
    exit 0
fi

[ -f "$SRC" ] || { echo "ERROR: push $SRC first (or set SRC_NVM)"; exit 1; }
GOT="$(sha256sum "$SRC" | awk '{print $1}')"
if [ -n "$EXPECTED_SHA256" ] && [ "$GOT" != "$EXPECTED_SHA256" ]; then
    echo "ERROR: $SRC sha256 mismatch: $GOT != $EXPECTED_SHA256" >&2
    exit 1
fi
[ -d "$DRV" ] || { echo "ERROR: $DRV missing"; exit 1; }

# Preserve stock WOF file via mv (never overwrite a WOF-reparse file in-place!)
if [ -e "$DST" ] || [ -L "$DST" ]; then
    if [ ! -e "$BAK" ] && [ ! -L "$BAK" ]; then
        mv "$DST" "$BAK"
    fi
fi
cp "$SRC" "$DST.new"
mv -f "$DST.new" "$DST"
sync
VER="$(sha256sum "$DST" | awk '{print $1}')"
[ "$VER" = "$GOT" ] || { echo "ERROR: verify failed: $VER != $GOT"; exit 1; }
echo "STAGED_OK: $DST ($VER)"
