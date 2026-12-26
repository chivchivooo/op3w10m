[Overview](../INSTALL.md) · [1. Backup](1-backup.md) · **2. Partition** · [3. Install](3-install.md) · [4. Boot & Recovery](4-boot-and-recovery.md)

# Step 2: Partition Storage

> **Warning:** This replaces Android `userdata` (`sda15`) with five Windows 10 Mobile partitions. Make sure you completed [Step 1](1-backup.md) first. Partitions `sda1..sda14` are preserved bit-for-bit.

---

## Partition Layout (`/dev/block/sda`)

| Partition | Name | Size | Filesystem | Purpose |
| --- | --- | ---: | --- | --- |
| `sda15` | `EFIESP` | 64 MiB | FAT16 (4K) | UEFI bootloader (`BCD`, `bootarm.efi`, `tzapps`) |
| `sda16` | `MainOS` | 4096 MiB | NTFS | Windows 10 Mobile OS, drivers, firmware, registry |
| `sda17` | `PLAT` | 16 MiB | FAT16 (4K) | Mounted at `C:\DPP` (isolated modem EFS & platform files) |
| `sda18` | `MMOS` | 16 MiB | FAT16 (4K) | Windows Mobile Update / MMOS partition |
| `sda19` | `Data` | ~49.5 GiB | NTFS | User data, apps, profiles |

---

## 1. Generate the New GPT on Your PC

Run `make_op3_w10m_gpt.py` against the primary GPT backup you pulled in Step 1:

**Windows (PowerShell):**
```powershell
python tools\make_op3_w10m_gpt.py --backup .\backup\sda-gpt-primary-clean.bin --out-pri .\out\sda-w10m-primary.bin --out-bak .\out\sda-w10m-backup.bin
```

**Linux / macOS:**
```bash
python3 tools/make_op3_w10m_gpt.py \
  --backup ./backup/sda-gpt-primary-clean.bin \
  --out-pri ./out/sda-w10m-primary.bin \
  --out-bak ./out/sda-w10m-backup.bin
```

Note two values from the output:
- **`seek=<NUMBER>`** — the backup GPT sector offset (`alt_lba - 1`, typically `14145534` on a 64 GB OnePlus 3). You need it in the next command.
- **`TARGET_DISK_GUID=<UUID>`** — your phone's unique `sda` DiskGUID. You need it in Step 3 to patch the Windows BCD.

---

## 2. Write Primary and Backup GPT in TWRP

With the phone in TWRP, unmount `/data` if mounted and push both 8 KiB GPT blobs to `/tmp/`:

```bash
adb shell 'umount /data /sdcard 2>/dev/null; true'
adb push ./out/sda-w10m-primary.bin /tmp/sda-w10m-primary.bin
adb push ./out/sda-w10m-backup.bin /tmp/sda-w10m-backup.bin
```

Write the primary GPT (LBA `1..2`, leaving the Protective MBR at LBA `0` untouched), write the backup GPT (replacing `<SEEK>` with the exact `seek=` number printed above, e.g. `14145534`), and reload the partition table:

```bash
adb shell 'dd if=/tmp/sda-w10m-primary.bin of=/dev/block/sda bs=4096 seek=1 count=2 conv=notrunc'
adb shell 'dd if=/tmp/sda-w10m-backup.bin of=/dev/block/sda bs=4096 seek=<SEEK> count=2 conv=notrunc'
adb shell 'sync && partprobe /dev/block/sda'
adb shell 'rm -f /tmp/sda-w10m-primary.bin /tmp/sda-w10m-backup.bin'
```

Verify all five new partitions are visible:

```bash
adb shell 'ls -l /dev/block/sda15 /dev/block/sda16 /dev/block/sda17 /dev/block/sda18 /dev/block/sda19'
```

*(If `sda15..sda19` do not show up immediately, tap **Reboot → Recovery** in TWRP so the kernel rescans `/dev/block/sda`.)*

---

## 3. Format `Data` (`sda19`) as 4K NTFS

```bash
adb shell '/sbin/mkfs.ntfs -f -s 4096 -c 4096 -L Data /dev/block/sda19 && sync'
adb shell '/sbin/blkid /dev/block/sda19'
```

Confirm `blkid` reports `LABEL="Data"` and `TYPE="ntfs"`.

---

[← Step 1: Prerequisites & Backup](1-backup.md) | [Next: Step 3 — Install Windows 10 Mobile →](3-install.md)
