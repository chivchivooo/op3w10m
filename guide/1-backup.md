[Overview](../INSTALL.md) · **1. Backup** · [2. Partition](2-partition.md) · [3. Install](3-install.md) · [4. Boot & Recovery](4-boot-and-recovery.md)

# Step 1: Prerequisites & Backup

> **Warning:** Step 2 replaces Android's `userdata` partition (`sda15`) with Windows partitions. Back up your phone first and keep a copy of `./backup/` safely off the device.

*If you have multiple devices connected, pass `-s <serial>` to `adb` and `fastboot`.*

---

## What You Need

- **OnePlus 3** (64 GB UFS) with an unlocked bootloader and **TWRP 3.7.0** installed.
- **PC** (Windows, Linux, or macOS) with `adb`, `fastboot`, and **Python 3**:
  ```bash
  pip install pefile capstone unicorn python-registry
  ```
- **Linux or WSL2** with `dosfstools` and `mtools` (to create the 4K FAT16 images). Only install `clang`, `lld`, `llvm`, and `acpica-tools` if you want to compile the boot image or drivers from source instead of using prebuilt ones. Release `v2.0.0` contains drivers only, so its boot image (v3) has to be built.
- **HP Elite x3 Windows 10 Mobile FFU** (`10.0.14393.953`, e.g. `MR5_Elite_x3-retail-0002.0000.0037.0001`), legally obtained on your own (not distributed in this repository).
- **For offline registry hive patchers:** `hivedit.py` from `w10m-alioth-liveboot`, placed in `tools/` (or set `HIVEDIT_DIR=/path/to/dir`).

---

## 1. Boot Into TWRP

1. Power off your OnePlus 3, hold **Power + Volume Down** to enter bootloader, and choose **Recovery** (TWRP 3.7.0).
2. Connect the phone to your PC over USB and verify ADB sees it:
   ```bash
   adb devices
   ```
   You should see your device listed as `recovery`.

---

## 2. Back Up the Partition Table (GPT)

Pull both the primary GPT (first 64 KiB) and backup GPT (last 64 KiB) of `/dev/block/sda`.

**Windows (PowerShell):**
```powershell
New-Item -ItemType Directory -Force .\backup | Out-Null
adb shell 'dd if=/dev/block/sda bs=4096 count=16 of=/tmp/sda-gpt-primary-clean.bin'
adb shell 'dd if=/dev/block/sda bs=4096 skip=$(( $(blockdev --getsize64 /dev/block/sda) / 4096 - 16 )) count=16 of=/tmp/sda-gpt-backup-clean.bin'
adb pull /tmp/sda-gpt-primary-clean.bin .\backup\
adb pull /tmp/sda-gpt-backup-clean.bin .\backup\
adb shell 'rm -f /tmp/sda-gpt-primary-clean.bin /tmp/sda-gpt-backup-clean.bin'
```

**Linux / macOS:**
```bash
mkdir -p ./backup
adb shell 'dd if=/dev/block/sda bs=4096 count=16 of=/tmp/sda-gpt-primary-clean.bin'
adb shell 'dd if=/dev/block/sda bs=4096 skip=$(( $(blockdev --getsize64 /dev/block/sda) / 4096 - 16 )) count=16 of=/tmp/sda-gpt-backup-clean.bin'
adb pull /tmp/sda-gpt-primary-clean.bin ./backup/
adb pull /tmp/sda-gpt-backup-clean.bin ./backup/
adb shell 'rm -f /tmp/sda-gpt-primary-clean.bin /tmp/sda-gpt-backup-clean.bin'
```

---

## 3. Back Up Critical Stock Partitions

Pull raw backups of `boot`, `aboot`, `tz`, `persist`, and all four modem EFS partitions (`modemst1`, `modemst2`, `fsg`, `fsc`).

**Windows (PowerShell):**
```powershell
foreach ($p in 'boot','aboot','tz','persist','modemst1','modemst2','fsg','fsc') {
  adb shell "dd if=/dev/block/bootdevice/by-name/$p of=/tmp/$p.img"
  adb pull "/tmp/$p.img" ".\backup\$p.img"
  adb shell "rm -f /tmp/$p.img"
}
```

**Linux / macOS:**
```bash
for p in boot aboot tz persist modemst1 modemst2 fsg fsc; do
  adb shell "dd if=/dev/block/bootdevice/by-name/$p of=/tmp/$p.img"
  adb pull "/tmp/$p.img" "./backup/$p.img"
  adb shell "rm -f /tmp/$p.img"
done
```

---

## 4. Verify Your Backups

Confirm all 10 files exist in `./backup/` and are non-zero (`sda-gpt-primary-clean.bin` and `sda-gpt-backup-clean.bin` must each be exactly `65,536` bytes):

- `sda-gpt-primary-clean.bin`, `sda-gpt-backup-clean.bin`
- `boot.img`, `aboot.img`, `tz.img`, `persist.img`, `modemst1.img`, `modemst2.img`, `fsg.img`, `fsc.img`

Copy `./backup/` to safe offline storage before continuing.

> **Note on stock Android files:** Repartitioning only replaces `sda15` (`userdata`); `sda1..sda14`, `system`, `modem`, and `persist` are untouched. In Step 3, the optional Bluetooth, camera, modem, and firmware patchers also use your own device's `/persist/bluetooth/.bt_nv.bin`, `/system/vendor/lib/libmmcamera_imx298.so`, `/system/vendor/lib/libmmcamera_imx179.so`, and `/firmware/image/` (`modem.*`, `mba.mbn`, `venus.*`, `slpi.*`, `fpctzapp.*`).

---

[← Overview](../INSTALL.md) | [Next: Step 2 — Partition Storage →](2-partition.md)
