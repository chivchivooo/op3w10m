#!/usr/bin/env bash
# Build 4K-sector FAT16 images for EFIESP (64M), PLAT (16M), and MMOS (16M)
# from your own extracted HP Elite x3 W10M FFU partitions, patching the BCD DiskGUID
# to match your OnePlus 3's /dev/block/sda GPT DiskGUID.
#
# Usage:
#   FFU_EXTRACT_DIR=/path/to/ffu-extract OUT_DIR=/path/to/out TARGET_DISK_GUID=<your-sda-disk-guid> ./build_w10m_fats.sh
set -euo pipefail

FFU_EXTRACT_DIR="${FFU_EXTRACT_DIR:?Set FFU_EXTRACT_DIR to extracted HP Elite x3 FFU directory (containing EFIESP, PLAT, MMOS)}"
OUT_DIR="${OUT_DIR:-./out}"
TARGET_DISK_GUID="${TARGET_DISK_GUID:?Set TARGET_DISK_GUID to your OnePlus 3 sda GPT DiskGUID (printed by tools/make_op3_w10m_gpt.py)}"

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
cp -a "$FFU_EXTRACT_DIR/EFIESP" "$stage/EFIESP"

python3 - "$stage/EFIESP/EFI/Microsoft/boot/BCD" "$TARGET_DISK_GUID" << 'PY'
import sys, uuid
p, target_guid = sys.argv[1], sys.argv[2]
data = bytearray(open(p, "rb").read())
old = uuid.UUID("ae420040-13dd-41f2-ae7f-0dc35854c8d7").bytes_le  # Stock HP Elite x3 FFU DiskGUID
new = uuid.UUID(target_guid).bytes_le
cnt = 0
i = 0
while True:
    j = data.find(old, i)
    if j < 0:
        break
    data[j:j+16] = new
    cnt += 1
    i = j + 16
assert cnt == 9, f"Expected 9 DiskGUID hits, got {cnt}"
open(p, "wb").write(data)
print(f"Patched {cnt} DiskGUID occurrences in staged BCD -> {target_guid}")
PY

mkdir -p "$OUT_DIR"
rm -f "$OUT_DIR/EFIESP-4k.img" "$OUT_DIR/PLAT-4k.img" "$OUT_DIR/MMOS-4k.img"

truncate -s 64M "$OUT_DIR/EFIESP-4k.img"
mkfs.vfat -F 16 -S 4096 -s 1 -n EFIESP "$OUT_DIR/EFIESP-4k.img"
mcopy -i "$OUT_DIR/EFIESP-4k.img" -s "$stage/EFIESP"/* ::/

truncate -s 16M "$OUT_DIR/PLAT-4k.img"
mkfs.vfat -F 16 -S 4096 -s 1 -n PLAT "$OUT_DIR/PLAT-4k.img"
mcopy -i "$OUT_DIR/PLAT-4k.img" -s "$FFU_EXTRACT_DIR/PLAT"/* ::/

truncate -s 16M "$OUT_DIR/MMOS-4k.img"
mkfs.vfat -F 16 -S 4096 -s 1 -n MMOS "$OUT_DIR/MMOS-4k.img"
mcopy -i "$OUT_DIR/MMOS-4k.img" -s "$FFU_EXTRACT_DIR/MMOS"/* ::/

mdir -i "$OUT_DIR/EFIESP-4k.img" ::/EFI/boot
mdir -i "$OUT_DIR/EFIESP-4k.img" ::/EFI/Microsoft/boot
ls -lh "$OUT_DIR/EFIESP-4k.img" "$OUT_DIR/PLAT-4k.img" "$OUT_DIR/MMOS-4k.img"
