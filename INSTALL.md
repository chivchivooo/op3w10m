# Installation, Backup & Recovery Guide (`op3w10m`)

> **WARNING:** Repartitioning UFS storage and editing NTFS Windows partitions carries real data-loss risk. **Back up all critical OnePlus 3 partitions off-device before changing a single byte.** Test with temporary `fastboot boot` first; only flash `boot` permanently after verifying everything works and keeping a verified backup of stock `boot.img`.

---

## 1. Prerequisites

### Hardware & Recovery
- **OnePlus 3** (MSM8996, 64 GB UFS) with an unlocked bootloader.
- **TWRP 3.7.0** (with `ntfs-3g` / `/sbin/mount.ntfs`, `/sbin/fsck.ntfs`, `sgdisk`, and root `adb shell`).

### Host Tooling
- Windows or Linux/WSL2 host with `adb`, `fastboot`, `python3` (`pefile`, `capstone`, `unicorn`, `python-registry`).
- For building boot images & clean-room drivers from source: `clang`, `lld-link`, `ld.lld`, `llvm-dlltool`, `llvm-objcopy`, `llvm-nm`, `acpica-tools` (`iasl`, `acpiexec`), `dosfstools`, `mtools`.
- For offline zero-growth registry hive edits: `hivedit.py` (from `w10m-alioth-liveboot`) placed in `tools/` or referenced via `HIVEDIT_DIR=/path/to/dir`.

### User-Supplied Proprietary Files (NOT Distributed in Git)
1. **HP Elite x3 Windows 10 Mobile FFU** (`10.0.14393.953`, e.g. `MR5_Elite_x3-retail-0002.0000.0037.0001`), legally obtained and extracted into `EFIESP/`, `MainOS/`, `PLAT/`, `MMOS/`.
2. **OnePlus 3 Stock Android Files** extracted from your own device:
   - Stock `boot.img` (for `stock-dtb-section.bin` & `stock-ramdisk.gz`) and `aboot.img`
   - `/system/vendor/lib/libmmcamera_imx298.so` and `libmmcamera_imx179.so`
   - `/firmware/image/` split firmware (`modem.*`, `mba.mbn`, `venus.*`, `slpi.*`, `fpctzapp.*`)
   - `/persist/bluetooth/.bt_nv.bin` (for your device's factory Bluetooth MAC)

---

## 2. Mandatory Partition Backups (DO THIS FIRST)

Boot into TWRP recovery and pull full raw backups of all critical partitions to your PC **before** touching GPT or flashing anything:

```bash
# 1. Primary & backup GPT of /dev/block/sda (64 KiB = 16 x 4K sectors)
adb -s <OP3_SERIAL> shell "dd if=/dev/block/sda bs=4096 count=16 of=/tmp/sda-gpt-primary-clean.bin"
adb -s <OP3_SERIAL> pull /tmp/sda-gpt-primary-clean.bin ./backup/

# 2. Android boot, bootloader (aboot), TrustZone, persist, and ALL modem EFS partitions
for part in boot aboot tz persist modemst1 modemst2 fsg fsc; do
  adb -s <OP3_SERIAL> shell "dd if=/dev/block/bootdevice/by-name/$part of=/tmp/$part.img"
  adb -s <OP3_SERIAL> pull /tmp/$part.img ./backup/
  adb -s <OP3_SERIAL> shell "rm -f /tmp/$part.img"
done
```

Verify every backup file is non-zero and store a copy safely offline.

---

## 3. UFS Partition Layout (`/dev/block/sda`)

`tools/make_op3_w10m_gpt.py` preserves `sda1..sda14` bit-for-bit and replaces `sda15` (`userdata`) with five 4K-aligned Windows 10 Mobile partitions:

| Partition | Name | Size | Filesystem | Purpose |
| --- | --- | ---: | --- | --- |
| `sda15` | `EFIESP` | 64 MiB | FAT16 (4K) | `EFI\Microsoft\Boot\BCD`, `bootarm.efi`, `tzapps\fpctzapp.mbn` |
| `sda16` | `MainOS` | 4096 MiB | NTFS | Windows 10 Mobile OS, drivers, firmware, `SYSTEM`/`SOFTWARE` hives |
| `sda17` | `PLAT` | 16 MiB | FAT16 (4K) | Mounted at `MainOS\DPP` (`Inode 40`) — isolated `bootmodem_fs{1,2,g,c}` EFS |
| `sda18` | `MMOS` | 16 MiB | FAT16 (4K) | Windows Mobile Update / MMOS partition |
| `sda19` | `Data` | ~49.5 GiB | NTFS | User data, `StateRepository-Machine.srd`, apps, ETW traces |

Generate the updated GPT and 4K FAT16 images:

```bash
# Inspect your OP3 sda DiskGUID (do NOT reuse another device's DiskGUID)
adb -s <OP3_SERIAL> shell "sgdisk -p /dev/block/sda | grep 'Disk identifier'"

# Generate updated primary & backup GPT blobs
python3 tools/make_op3_w10m_gpt.py \
  --backup ./backup/sda-gpt-primary-clean.bin \
  --out-pri ./out/sda-w10m-primary.bin \
  --out-bak ./out/sda-w10m-backup.bin

# Build EFIESP-4k.img, PLAT-4k.img, MMOS-4k.img with your sda DiskGUID patched into BCD
FFU_EXTRACT_DIR=/path/to/ffu-extract \
OUT_DIR=./out \
TARGET_DISK_GUID=<YOUR-OP3-SDA-DISK-GUID> \
bash tools/build_w10m_fats.sh
```

Write `EFIESP`, `MainOS`, `PLAT`, `MMOS`, and format `Data` as NTFS, then restore native `1080×1920` UIX resource DLLs (`ALL APPLICATION PACKAGES` NTFS ACLs intact).

---

## 4. Golden Rules for Offline NTFS Edits (CRITICAL — NEVER VIOLATE)

Every offline hive, driver, firmware, or database edit performed from TWRP **MUST** follow these four hardware-verified invariants:

### Rule 1 — Strict In-Place Registry Hive Overwrite (`sda16` `MainOS`)
- **NEVER** `mv`, `rm`, or unlink `Windows/System32/config/SYSTEM` or `SOFTWARE`.
- Always pull `SYSTEM`, `SYSTEM.LOG1`, `SYSTEM.LOG2` (and `SOFTWARE*`), replay dirty transaction logs with `tools/hive_replay.py`, apply zero-growth edits (`new_size == orig_size`), and write back **strictly in-place**:
  ```sh
  cat /tmp/SYSTEM.new > /tmp/m/Windows/System32/config/SYSTEM
  : > /tmp/m/Windows/System32/config/SYSTEM.LOG1
  : > /tmp/m/Windows/System32/config/SYSTEM.LOG2
  sync
  ```
- This preserves original NTFS MFT inodes (`SYSTEM`, `SOFTWARE`) and `SYSTEM+Administrators` Security Descriptors. Always verify via a fresh read-only unmount + remount (`umount` then `mount.ntfs -o ro`, never `-o remount`).

### Rule 2 — `MainOS\DPP` (`Inode 40`) & `PLAT` (`sda17`) EFS Isolation
- **NEVER** delete or replace `MainOS\DPP` (an NTFS volume reparse point `0xA0000003` targeting `sda17` `PLAT`) with a regular directory. Replacing it triggers `AccountProvSvc.dll -> SecMgr.sys` `IOCTL 0x0022E028` NULL-DACL lockdown on `C:` and breaks AppContainer apps.
- Always keep `QCREMOTEFS\FileBased = 1` in **BOTH** `ControlSet001\Services\QCREMOTEFS` and `DriverDatabase` (`patchers/modem_gps/patch_system_rfs_filebased.py`) so modem EFS files stay strictly on `sda17` (`PLAT`) with **zero writes** to physical UFS modem partitions (`sdf1`/`sdf2`/`sde7`/`sdf3`/`sda2`).

### Rule 3 — `StateRepository-Machine.srd` (`sda19` `Data`) & Post-Debloat Rollback
- Always preserve `journal_mode=wal` and the original NTFS inode via strict in-place `cat new > StateRepository-Machine.srd`, `: > StateRepository-Machine.srd-wal`, and `rm -f StateRepository-Machine.srd-shm`.
- **NEVER** restore a pre-debloat `SOFTWARE` hive or `StateRepository-Machine.srd` after running live `PackageManager` HP app removal — always delta-patch the freshest post-debloat hives.

### Rule 4 — WOF Reparse Symlinks (`0x80000017`) & ACDB Locations (`sda16`)
- Retail FFU files on `MainOS` are frequently WOF-compressed reparse files (`0x80000017`) that appear as dangling symlinks to TWRP `ntfs-3g`.
- **NEVER** `cp` over or `sha256sum` a WOF symlink directly! Always test `[ -e "$f" ] || [ -L "$f" ]`, move the stock WOF file aside with `mv "$f" "$f.bak_stock"`, copy your replacement to `"$f.tmp"`, verify its SHA-256, `mv -f "$f.tmp" "$f"`, `sync`, and re-verify on a fresh read-only mount.
- Audio calibration files (`Codec_cal_8996.acdb`, `Handset_cal_8996.acdb`, `Speaker_cal_8996.acdb`, `Headset_cal_8996.acdb`) belong in **`Windows\System32\`** (NOT `Windows\System32\Drivers\`).

---

## 5. Building & Staging Platform Components

### 5.1 Clean-Room Drivers (`drivers/`)
Build all three clean-room ARM32 WDM drivers (or use the matching verified binaries from GitHub Release `v1.0.0`):
```bash
bash drivers/op3touch/build_op3touch.sh     op3touch.sys
bash drivers/op3batt/build_op3batt.sh       op3batt.sys
bash drivers/op3fpcwbdi/build_op3fpcwbdi.sh op3fpcwbdi.sys
```
Stage them into `MainOS\Windows\System32\Drivers\` (WOF-safe) and apply their registry entries using `drivers/op3batt/stage_op3batt_hive.py` and `drivers/op3fpcwbdi/stage_op3fpcwbdi_hive.py`.

### 5.2 Binary Patchers (`patchers/`)
Run each patcher offline against your own legally extracted HP Elite x3 & OnePlus 3 binaries:
1. **Core Stability (`QcTree8996` + `qcpmic8996`):**
   - `python3 patchers/qctree_cpu0_fix/patch_qctree_cpu0.py -i <stock_QcTree8996.sys> -o QcTree8996.bypass4_cpu0.sys --verify`
   - `python3 patchers/qcpmic_sid2_fix/patch_qcpmic_sid2.py --stock <stock_qcpmic8996.sys> --out qcpmic8996.pmi8994_sid2.sys`
2. **Bluetooth BD_ADDR (`QCA6174`):**
   - `python3 patchers/bluetooth/patch_bt_nvm_bdaddr.py -i <stock_nvm_tlv_3.2.bin> -o nvm_tlv_3.2.op3.bin --bt-nv <backup/.bt_nv.bin>`
3. **Dual Cameras (`IMX298` Rear + `IMX179` Front):**
   - `patchers/camera/patch_ov16860_to_imx298.py` & `patchers/camera/patch_imx268_to_imx179_v2.py` (see `patchers/camera/README.md`)
4. **SLPI Sensors, Audio ACDBs, Modem/GPS, NFC/OTG/CPU P-States/Venus:**
   - Stage `patchers/sensors/qcSensorsDefaults.op3_v3.conf` via `stage_sensors_v3.sh`
   - Apply ACDB & hive scripts under `patchers/audio_acdb/`, `patchers/modem_gps/`, and `patchers/platform_hives/`
5. **HP Bloatware Removal & WDP Hardening (`patchers/hp_debloat/`):**
   - Follow the 3-step live `PackageManager.RemovePackageAsync` flow in `patchers/hp_debloat/README.md`, then re-disable and harden Windows Device Portal (`enable_device_portal_hive.py --disable`).
6. **Optional Device Information Branding (`patchers/device_info_brand/`):**
   - `python3 patchers/device_info_brand/patch_device_info.py <SYSTEM.replayed> <SYSTEM.branded>`

### 5.3 Boot Image (`boot/grand_master_v2/`)
To build both the 292 s diagnostic image and the unguarded daily interactive image from source:
```bash
PROPRIETARY_DIR=/path/to/your_extracted_proprietary_files \
OUT_DIR=./out/grand_master_v2 \
bash boot/grand_master_v2/build_grand_master_v2.sh
```
Or download the prebuilt `op3_w10m_grand_master_v2_unguarded.img` from Release `v1.0.0` (verify against `SHA256SUMS.txt`).

---

## 6. Booting Windows 10 Mobile

From TWRP recovery over USB (temporary non-destructive boot — recommended for initial testing):

```bash
adb -s <OP3_SERIAL> reboot bootloader
fastboot -s <OP3_SERIAL> boot op3_w10m_grand_master_v2_unguarded.img
```

Once verified (with `./backup/boot.img` safely stored off-device), you can optionally flash the image to `boot` so the phone boots straight into Windows 10 Mobile standalone without a PC (`recovery`/TWRP remains untouched):

```bash
fastboot -s <OP3_SERIAL> flash boot op3_w10m_grand_master_v2_unguarded.img
fastboot -s <OP3_SERIAL> reboot
```

Wait ~35–55 seconds for UEFI SEC/DXE, Windows kernel initialization, Adreno 530 `1080×1920 @ 60 Hz` bringup, and the Start screen.

---

## 7. Recovery & Rollback

- **Returning to Android / TWRP:** If using temporary `fastboot boot`, a cold reboot returns directly to Android/TWRP. If you flashed W10M to `boot`, enter bootloader (Power + Volume Down) and restore stock `boot.img`:
  ```bash
  fastboot -s <OP3_SERIAL> flash boot ./backup/boot.img
  ```
- **Rolling back an individual staged driver/firmware/ACDB:** Every staging script preserves the stock WOF original as `*.bak_stock` and implements `--rollback`.
- **Restoring original Android partitioning:** From TWRP, restore `./backup/sda-gpt-primary-clean.bin` and backup GPT, then wipe/reformat `userdata` (`sda15`).
