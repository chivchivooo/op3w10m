[Overview](../INSTALL.md) · [1. Backup](1-backup.md) · [2. Partition](2-partition.md) · **3. Install** · [4. Boot & Recovery](4-boot-and-recovery.md)

# Step 3: Build and Install Windows 10 Mobile

One script builds the finished Windows partitions on your PC, from your HP image and the backup of your phone. A second one writes them to the phone. Run everything in Linux or WSL2, in the folder of this repository.

---

## 1. Download the 1080 × 1920 Screen Files

The HP Elite x3 has a 1440 × 2560 screen. Microsoft's own packages for 1080 × 1920 are still on its update server:

```bash
mkdir -p res1080 && cd res1080
U=http://download.windowsupdate.com/c/msdownload/update/software/dflt/2017/04
curl -fLO $U/microsoft.mainos.production_res_1080x1920.cbs_9e3dc3a97dea3802d7b85a9357d46e894314a9cb.cab
curl -fLO ${U/\/c\//\/d\/}/microsoft.prerelease_protected.mainos_res_1080x1920.cbs_6d6667aae61e60be3512da4a4378155eabb792e9.cab
sha1sum *.cab      # the same value as at the end of each file name
cd ..
```

---

## 2. Build Windows

```bash
sudo venv/bin/python install/build_windows.py --ffu Elite_x3.ffu --phone ./backup --resources ./res1080 --out ./out
```

This takes a few minutes. If a tool or a file is missing, the script lists it and stops. It

- copies `MainOS` and `Data` into file systems with 4096-byte sectors, which the storage of the phone needs,
- builds the drivers of this repository and patches HP's drivers,
- adds the firmware of your OnePlus 3 and the screen files,
- writes all registry settings (they are listed in [`install/settings.py`](../install/settings.py)). Automatic system updates are off: they are made for the HP Elite x3 and would replace the drivers,
- lets the boot loader start drivers without a Microsoft signature.

---

## 3. Build the Boot Image

`out/files` contains everything [boot/grand_master_v3](../boot/grand_master_v3/README.md) needs. The two tools `LzmaCompress` (EDK2 BaseTools) and `mkbootimg.py` are explained there.

```bash
PROPRIETARY_DIR=./out/files OUT_DIR=./out \
LZMA_COMPRESS=/path/to/LzmaCompress MKBOOTIMG_CMD="python3 /path/to/mkbootimg.py" \
bash boot/grand_master_v3/build_grand_master_v3.sh
```

---

## 4. Write Windows to the Phone

> **This erases `sda15` to `sda19`.** Step 2 must be done and the phone must be in TWRP.

```bash
python3 install/write_windows.py ./out
```

The script checks the partition names and sizes first, and reads everything back afterwards. In WSL2, use the Windows version: `python install\write_windows.py out`.

---

## 5. After the First Start

1. Start Windows as described in [Step 4](4-boot-and-recovery.md), finish the setup and connect to Wi-Fi.
2. Unplug the cable and power the phone off from the Windows menu. The first time it can stay on the "goodbye" screen for a while, do not hold Power. The script refuses to work if Windows was cut off.
3. Start TWRP and run:

```bash
python3 install/after_first_start.py
```

Windows creates the Wi-Fi settings during the first start, so this part cannot be done earlier. Without it the phone does not reach deep standby.

**Fingerprint.** Add a PIN first, then the finger. After every start of the phone:

1. Sign in with the PIN once.
2. From then on the finger unlocks the phone, until the next restart.

If the lock screen still says *"Before you can use your fingerprint to sign in…"* after you signed in with the PIN, remove the fingerprint in the settings and add it again.

**Newer drivers.** To replace one driver later without a new installation: power Windows off from its menu, start TWRP and run `python3 install/update_driver.py op3batt.sys`. The old driver is kept; `--back` puts it back.

HP's apps can be removed later: [patchers/hp_debloat](../patchers/hp_debloat/README.md).

---

## Never Do This

- Never delete or replace `MainOS\DPP`. It leads to `sda17` and keeps the modem data of Windows away from your phone's own modem partitions.
- Never run `fsck.ntfs -d` or `ntfsfix -d` on `sda16` or `sda19`. It damages the access rules and apps stop working.
- Never delete `SYSTEM` or `SOFTWARE`, only overwrite their contents.
- Never install system updates from **Settings → Update & security**. Updates of apps in the Store are fine.

---

[← Step 2: Partition Storage](2-partition.md) | [Next: Step 4 — Boot & Recovery →](4-boot-and-recovery.md)
