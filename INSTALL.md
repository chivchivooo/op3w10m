# Installation Guide (`op3w10m`)

> **Warning:** Repartitioning UFS storage wipes Android's `userdata` (`sda15`). **Back up all critical partitions off-device before changing anything.** Test with temporary `fastboot boot` first, and only flash `boot` permanently once you have verified everything works and stored a backup of stock `boot.img`.

*All commands assume one phone is connected. If multiple devices are connected, pass `-s <serial>` to `adb` and `fastboot`.*

---

> **Status:** installed from scratch on one OnePlus 3 on 27 December 2026: back to Android's partition table, then the new table, Windows, setup, Wi-Fi, PIN and fingerprint. The switch against HP's system updates is new and has not been tested on a fresh installation. Other phones, and going back to a running Android, have not been tested.

## Follow These 4 Steps in Order

1. **[Step 1 — Prerequisites & Backup](guide/1-backup.md)**
   What you need and how to back up the stock GPT, `boot`, `aboot`, `tz`, `persist`, and modem EFS partitions to your PC.
2. **[Step 2 — Partition Storage](guide/2-partition.md)**
   Generate the 5-partition Windows layout (`EFIESP`, `MainOS`, `PLAT`, `MMOS`, `Data`), and write it in TWRP.
3. **[Step 3 — Install Windows 10 Mobile & Drivers](guide/3-install.md)**
   Build the finished Windows partitions on the PC with one script, build the boot image, and write everything to the phone.
4. **[Step 4 — Boot & Recovery](guide/4-boot-and-recovery.md)**
   Test with `fastboot boot`, optionally flash for standalone booting, or roll back cleanly to Android.

---

For deep technical architecture, platform invariants (NTFS hives, WOF, `MainOS\DPP` EFS isolation), and verified artifact checksums, see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
