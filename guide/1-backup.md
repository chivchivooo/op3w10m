[Overview](../INSTALL.md) · **1. Backup** · [2. Partition](2-partition.md) · [3. Install](3-install.md) · [4. Boot & Recovery](4-boot-and-recovery.md)

# Step 1: Prerequisites & Backup

> **Warning:** Step 2 replaces Android's `userdata` partition (`sda15`) with Windows partitions. Back up your phone first and keep a copy of `./backup/` safely off the device.

*If you have multiple devices connected, pass `-s <serial>` to `adb` and `fastboot`.*

---

## What You Need

- **OnePlus 3** (64 GB) with an unlocked bootloader, Android 9 and **TWRP 3.7.0**.
- **PC** with `adb` and `fastboot`, and **Linux or WSL2** with about 10 GB of free space.
- **HP Elite x3 image (FFU)**, Windows `10.0.14393.953`, for example `MR5_Elite_x3-retail-0002.0000.0037.0001`. It is not part of this repository.

Packages in Linux:

```bash
# Debian, Ubuntu
sudo apt install wimtools ntfs-3g mtools dosfstools attr libarchive-tools clang lld llvm acpica-tools python3-venv
# Arch
sudo pacman -S wimlib ntfs-3g mtools dosfstools attr clang lld llvm acpica

python3 -m venv venv && . venv/bin/activate
pip install pefile capstone unicorn keystone-engine python-registry
```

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
adb shell 'dd if=/dev/block/sda bs=4096 skip=$(( $(blockdev --getsz /dev/block/sda) / 8 - 16 )) count=16 of=/tmp/sda-gpt-backup-clean.bin'
adb pull /tmp/sda-gpt-primary-clean.bin .\backup\
adb pull /tmp/sda-gpt-backup-clean.bin .\backup\
adb shell 'rm -f /tmp/sda-gpt-primary-clean.bin /tmp/sda-gpt-backup-clean.bin'
```

**Linux / macOS:**
```bash
mkdir -p ./backup
adb shell 'dd if=/dev/block/sda bs=4096 count=16 of=/tmp/sda-gpt-primary-clean.bin'
adb shell 'dd if=/dev/block/sda bs=4096 skip=$(( $(blockdev --getsz /dev/block/sda) / 8 - 16 )) count=16 of=/tmp/sda-gpt-backup-clean.bin'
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

## 4. Copy the Files Windows Needs

Windows uses the firmware, camera data and addresses of **your** phone. Run this in Linux or WSL2 (or in Git Bash), in the folder that contains `backup/`:

```bash
adb shell 'mkdir -p /tmp/s /tmp/p; mount -o ro /dev/block/bootdevice/by-name/system /tmp/s; mount -o ro /dev/block/bootdevice/by-name/persist /tmp/p'
mkdir -p backup/lib
for f in libmmcamera_imx298 libmmcamera_imx179 libchromatix_imx298_common libchromatix_imx298_default_preview libois_rohm_bu63165gwl; do
  adb pull /tmp/s/vendor/lib/$f.so backup/lib/
done
adb pull /tmp/s/vendor/firmware/a530_zap.elf backup/
adb pull /tmp/p/wlan_mac.bin backup/
adb pull /tmp/p/bluetooth/.bt_nv.bin backup/bt_nv.bin
adb shell 'dd if=/dev/block/bootdevice/by-name/modem of=/tmp/modem.img'
adb pull /tmp/modem.img backup/
adb shell 'rm /tmp/modem.img; umount /tmp/s; umount /tmp/p'
```

---

## 5. Verify Your Backups

All files have to be there and must not be empty. The two `sda-gpt-*` files are exactly 65,536 bytes, and this must print `EFI PART` twice:

```bash
head -c 4104 backup/sda-gpt-primary-clean.bin | tail -c 8; echo; tail -c 4096 backup/sda-gpt-backup-clean.bin | head -c 8; echo
```

> An older version of this guide read the second file from the wrong place. If it does not contain `EFI PART`, make it again.

`wlan_mac.bin` is a text file with `Intf0MacAddress=`.

Copy `backup/` to another disk before continuing.

---

[← Overview](../INSTALL.md) | [Next: Step 2 — Partition Storage →](2-partition.md)
