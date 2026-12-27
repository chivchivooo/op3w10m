[Overview](../INSTALL.md) · [1. Backup](1-backup.md) · [2. Partition](2-partition.md) · [3. Install](3-install.md) · **4. Boot & Recovery**

# Step 4: Booting & Returning to Android

---

## 1. Test Boot First (`fastboot boot`, Recommended)

Booting temporarily leaves Android's `boot` partition untouched — a reboot brings you right back to Android/TWRP.

```bash
adb reboot bootloader
fastboot boot op3_w10m_grand_master_v3.img
```

Wait **35–55 seconds** for UEFI startup, Windows kernel boot, Adreno 530 `1080×1920 @ 60 Hz` display bringup, and the Start screen. The very first start installs all drivers and takes a few minutes until the setup appears.

---

## 2. Optional: Flash Permanently for Standalone Boot

Once temporary boot works cleanly **and** you have verified `./backup/boot.img` is safely backed up off-device, you can flash the boot image to `boot` so the phone starts straight into Windows 10 Mobile without a PC (`recovery`/TWRP remains untouched):

```bash
fastboot flash boot op3_w10m_grand_master_v3.img
fastboot reboot
```

---

## 3. If Something Does Not Work

`install/build_windows.py` always starts from the untouched HP image. Build again and write `MainOS.img` and `Data.bin` again; this erases Windows, its apps and settings.

---

## 4. Return Cleanly to Android

### Restore stock `boot.img` (if you flashed W10M to `boot`)

Hold **Power + Volume Down** to enter bootloader, then run:

```bash
fastboot flash boot ./backup/boot.img
```

### Restore the original Android partition table (GPT)

Enter bootloader (**Power + Volume Down**), choose **Recovery** (TWRP), push your GPT backups from [Step 1](1-backup.md), write both back to `/dev/block/sda`, and reload the partition table:

> Keep `count=6`: the backup file is longer than the partition table, and its next blocks belong to `persist`.

```bash
adb push ./backup/sda-gpt-primary-clean.bin /tmp/sda-gpt-primary-clean.bin
adb push ./backup/sda-gpt-backup-clean.bin /tmp/sda-gpt-backup-clean.bin
adb shell 'dd if=/tmp/sda-gpt-primary-clean.bin of=/dev/block/sda bs=4096 count=6'
adb shell 'dd if=/tmp/sda-gpt-backup-clean.bin of=/dev/block/sda bs=4096 skip=11 seek=$(( $(blockdev --getsz /dev/block/sda) / 8 - 5 )) count=5'
adb shell 'sync; umount /cache; partprobe /dev/block/sda'
adb shell 'rm -f /tmp/sda-gpt-primary-clean.bin /tmp/sda-gpt-backup-clean.bin'
```

### Reformat Android `userdata`

1. In TWRP, tap **Reboot → Recovery** so TWRP reloads the restored Android `userdata` (`sda15`) partition.
2. Go to **Wipe → Format Data**, type `yes`, then reboot into Android (or flash your Android ROM).

---

[← Step 3: Install Windows 10 Mobile](3-install.md) | [Back to Overview](../INSTALL.md)
