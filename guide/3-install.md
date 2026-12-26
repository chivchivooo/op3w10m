[Overview](../INSTALL.md) · [1. Backup](1-backup.md) · [2. Partition](2-partition.md) · **3. Install** · [4. Boot & Recovery](4-boot-and-recovery.md)

# Step 3: Install Windows 10 Mobile & Drivers

> **Three rules when editing `MainOS` / `Data` from TWRP** (see [ARCHITECTURE.md](../docs/ARCHITECTURE.md#2-critical-platform-invariants-do-not-break) for technical details):
> 1. **Never `mv` or delete `SYSTEM` / `SOFTWARE` registry hives** — always overwrite in-place (`cat new > target`) and truncate `.LOG1`/`.LOG2` (handled automatically by the repo staging scripts).
> 2. **Never delete or replace `MainOS\DPP`** — it is a volume mount point to `PLAT` (`sda17`) that keeps Windows modem data off your stock Android EFS partitions.
> 3. **Never copy directly over stock compressed files on `MainOS`** — rename the stock file aside (`mv file file.bak_stock`) first, then copy the replacement in (also handled automatically by the repo staging scripts).

---

## 1. Extract the FFU and Build 4K FAT16 Images

1. Extract your HP Elite x3 Windows 10 Mobile FFU (`10.0.14393.953`) into a folder (for example `./ffu-extract`) containing `MainOS.img` plus unpacked `EFIESP/`, `PLAT/`, and `MMOS/` directories.
2. On Linux or WSL2, build 4K-sector FAT16 images with your `TARGET_DISK_GUID` from [Step 2](2-partition.md) patched into the BCD:

```bash
FFU_EXTRACT_DIR=/path/to/ffu-extract \
OUT_DIR=./out \
TARGET_DISK_GUID=<YOUR-DISK-GUID> \
bash tools/build_w10m_fats.sh
```

This creates `./out/EFIESP-4k.img` (64 MiB), `./out/PLAT-4k.img` (16 MiB), and `./out/MMOS-4k.img` (16 MiB).

---

## 2. Flash `EFIESP`, `PLAT`, `MMOS`, and `MainOS` in TWRP

1. Write the three FAT16 images (`sda15`, `sda17`, `sda18`):
   ```bash
   adb push ./out/EFIESP-4k.img /tmp/EFIESP-4k.img
   adb push ./out/PLAT-4k.img /tmp/PLAT-4k.img
   adb push ./out/MMOS-4k.img /tmp/MMOS-4k.img
   adb shell 'dd if=/tmp/EFIESP-4k.img of=/dev/block/sda15 bs=4M && dd if=/tmp/PLAT-4k.img of=/dev/block/sda17 bs=4M && dd if=/tmp/MMOS-4k.img of=/dev/block/sda18 bs=4M && sync && rm -f /tmp/EFIESP-4k.img /tmp/PLAT-4k.img /tmp/MMOS-4k.img'
   ```

2. Write `MainOS.img` (~2.7 GiB) to `sda16`. Because `MainOS.img` is too large for `/tmp`, stage it temporarily on `Data` (`sda19`), flash it to `sda16`, and delete the temporary copy:
   ```bash
   adb shell 'mkdir -p /mnt/d && /sbin/mount.ntfs /dev/block/sda19 /mnt/d'
   adb push /path/to/ffu-extract/MainOS.img /mnt/d/MainOS.img
   adb shell 'dd if=/mnt/d/MainOS.img of=/dev/block/sda16 bs=4M && rm -f /mnt/d/MainOS.img && sync && umount /mnt/d'
   adb shell '/sbin/fsck.ntfs -d /dev/block/sda16'
   ```

---

## 3. Stage the Clean-Room OnePlus 3 Drivers

> **Do not mix versions.** Use either everything from Release `v1.0.0` (drivers and the v2 image), or everything from this source tree (drivers, the patchers below and the v3 image). The source tree is newer.

Download prebuilt `op3touch.sys`, `op3batt.sys`, and `op3fpcwbdi.sys` from GitHub Release `v1.0.0` (verify against `SHA256SUMS.txt`), **or** build them from source on Linux/WSL2:

```bash
bash drivers/op3touch/build_op3touch.sh     op3touch.sys
bash drivers/op3batt/build_op3batt.sh       op3batt.sys
bash drivers/op3fpcwbdi/build_op3fpcwbdi.sh op3fpcwbdi.sys
```

Pull `SYSTEM`, `SYSTEM.LOG1`, and `SYSTEM.LOG2` from `MainOS\Windows\System32\config\` and replay pending logs with `python3 tools/hive_replay.py SYSTEM SYSTEM.replayed`, then stage the drivers (chain each hive edit onto the previous output file so earlier changes are preserved):

- **Touch (`op3touch.sys`):** copy into `MainOS\Windows\System32\Drivers\op3touch.sys` (rename any existing file aside first).
- **Battery & RGB LED (`op3batt.sys`):**
  ```bash
  python3 drivers/op3batt/stage_op3batt_hive.py patch SYSTEM.replayed SYSTEM.op3batt
  adb push op3batt.sys /tmp/op3batt.sys
  adb push SYSTEM.op3batt /tmp/SYSTEM.op3batt
  adb push drivers/op3batt/stage_op3batt.sh /tmp/stage_op3batt.sh
  adb shell 'sh /tmp/stage_op3batt.sh'
  ```
- **Windows Hello Fingerprint (`op3fpcwbdi.sys`):**
  Stage your OP3-signed `fpctzapp.mbn` into `MainOS\Windows\System32\TzApps\` and `EFIESP\tzapps\`, then run:
  ```bash
  python3 drivers/op3fpcwbdi/stage_op3fpcwbdi_hive.py patch --mode stage2 --acpi-only SYSTEM.op3batt SYSTEM.op3fpcwbdi
  adb push op3fpcwbdi.sys /tmp/op3fpcwbdi.sys
  adb push SYSTEM.op3fpcwbdi /tmp/SYSTEM.op3fpcwbdi
  adb push drivers/op3fpcwbdi/stage_op3fpcwbdi.sh /tmp/stage_op3fpcwbdi.sh
  adb shell 'sh /tmp/stage_op3fpcwbdi.sh'
  ```

---

## 4. Apply Hardware Patchers

Run these offline patchers on your PC against your own extracted HP Elite x3 and OnePlus 3 files, then stage in TWRP:

1. **Core stability (required):**
   - `QcTree8996.sys` CPU0 fix (stage to `MainOS\Windows\System32\Drivers\QcTree8996.sys`, renaming the stock file aside first):
     ```bash
     python3 patchers/qctree_cpu0_fix/patch_qctree_cpu0.py -i <stock_QcTree8996.sys> -o QcTree8996.bypass4_cpu0.sys --verify
     ```
   - `qcpmic8996.sys` PMI8994 SID2 fix:
     ```bash
     python3 patchers/qcpmic_sid2_fix/patch_qcpmic_sid2.py --stock <stock_qcpmic8996.sys> --out qcpmic8996.pmi8994_sid2.sys
     adb push qcpmic8996.pmi8994_sid2.sys /tmp/qcpmic8996.pmi8994_sid2.sys
     adb push patchers/qcpmic_sid2_fix/stage_qcpmic_sid2.sh /tmp/stage_qcpmic_sid2.sh
     adb shell 'sh /tmp/stage_qcpmic_sid2.sh'
     ```

   - `qcpep8996.sys` power driver (stage it like `QcTree8996.sys`):
     ```bash
     python3 patchers/qcpep_op3/patch_qcpep.py --in-sys <stock_qcpep8996.sys> --out-sys qcpep8996.sys
     ```
     Service `qcpep` must have `Start = 3`, or Windows stops with `0xC0000428`. With the v3 image, the script below sets it together with the standby settings. Run it before the first start of Windows and once more after it:
     ```bash
     python3 patchers/platform_hives/stage_standby_hive.py SYSTEM.op3fpcwbdi SYSTEM.standby
     ```

2. **Sensors:**
   ```bash
   adb push patchers/sensors/qcSensorsDefaults.op3_v3.conf /tmp/qcSensorsDefaults.op3_v3.conf
   adb push patchers/sensors/stage_sensors_v3.sh /tmp/stage_sensors_v3.sh
   adb shell '/sbin/sh /tmp/stage_sensors_v3.sh /tmp/qcSensorsDefaults.op3_v3.conf'
   ```

3. **Bluetooth MAC (`QCA6174`):**
   ```bash
   python3 patchers/bluetooth/patch_bt_nvm_bdaddr.py -i <stock_nvm_tlv_3.2.bin> -o nvm_tlv_3.2.op3.bin --bt-nv ./backup/.bt_nv.bin
   ```
   Mount `MainOS` at `/mnt/mainos`, push `nvm_tlv_3.2.op3.bin` and `patchers/bluetooth/stage_bt_nvm_bdaddr.sh` to `/tmp/`, and run `adb shell 'sh /tmp/stage_bt_nvm_bdaddr.sh /mnt/mainos'`.

4. **Remaining subsystems (each directory has its own scripts & README):**
   - **Audio (`patchers/audio_acdb/`):** build speaker/mic/voice ACDBs and stage them into `MainOS\Windows\System32\` (not `Drivers\`).
   - **Modem & GPS (`patchers/modem_gps/`):** merge OP3 split modem firmware (`merge_verify_modem_mbns.py`), patch `QCREMOTEFS\FileBased=1` (`patch_system_rfs_filebased.py`), and stage with `stage_modem_gps_v2.sh` and `stage_modem_stage2.sh`.
   - **Dual Cameras (`patchers/camera/`):** see [patchers/camera/README.md](../patchers/camera/README.md).
   - **Flashlight (`patchers/pmi8996_flash/`):** run `patch_qcpmic_flash.py` on `qcpmic8996.pmi8994_sid2.sys`, and `patch_qccamflash.py` on the stock `qccamflash8996.sys`.
   - **Standby (`patchers/gpu_venus_sleep/`, `patchers/usb_vbus/`):** patch `qcdxkm8996.sys` and `ufxsynopsys.sys`. Without them the phone does not reach deep standby. Use with the v3 image.
   - **Proximity sensor (`patchers/proximity/`):** run `build_prox_hook.sh`, then `patch_qcipcrouter.py`. Without it the screen goes off as soon as a call starts.
   - **NFC, USB OTG & Venus (`patchers/platform_hives/`):** apply the hive scripts and `build_verify_venus_mbn.py`. `stage_cpu_pstates_hive.py` is for the v2 image only; it undoes the standby settings.
   - **HP Bloatware Removal (`patchers/hp_debloat/`):** run after first boot following [patchers/hp_debloat/README.md](../patchers/hp_debloat/README.md).
   - **Device Branding (optional):** `python3 patchers/device_info_brand/patch_device_info.py <SYSTEM.replayed> <SYSTEM.branded>`. `patch_usb_branding.py` in the same folder renames the phone on USB and the network.

Copy patched drivers to `MainOS\Windows\System32\Drivers\` under their original names, and rename the stock files aside first.

---

## 5. Get or Build the Boot Image

- **Prebuilt v2 (easiest):** Download `op3_w10m_grand_master_v2_unguarded.img` from GitHub Release `v1.0.0` and verify its SHA-256 against `SHA256SUMS.txt`.
- **v3 from source, newest:** see [boot/grand_master_v3/README.md](../boot/grand_master_v3/README.md). In step 4 use `op3_w10m_grand_master_v3.img` in place of the v2 name.
- **v2 from source (Linux/WSL2):** Place your extracted `elite-x3-uefi-nopatch.fd`, `mcfg.acp`, `facp.acp`, `facs.acp`, `madt.acp`, `gtdt.acp`, `csrt.acp`, `stock-dtb-section.bin`, `stock-ramdisk.gz`, and `aboot.img` into `PROPRIETARY_DIR`, then run:
  ```bash
  PROPRIETARY_DIR=/path/to/proprietary \
  OUT_DIR=./out/grand_master_v2 \
  bash boot/grand_master_v2/build_grand_master_v2.sh
  ```

---

## 6. Fix Sign-In PIN & Windows Hello ACL (After First Boot)

After booting Windows 10 Mobile once (so `Data` initializes), if **Settings → Accounts → Sign-in options → Add PIN** fails with *"Something went wrong"*, reboot into TWRP and run this single command to move the broken-ACL `SystemCertificates/My` directory aside so Windows recreates it cleanly on next boot:

```bash
adb shell 'mkdir -p /mnt/d && /sbin/fsck.ntfs -d /dev/block/sda19 && /sbin/mount.ntfs /dev/block/sda19 /mnt/d && mv /mnt/d/Users/DefApps/APPDATA/ROAMING/MICROSOFT/SystemCertificates/My /mnt/d/Users/DefApps/APPDATA/ROAMING/MICROSOFT/SystemCertificates_My.bak && sync && umount /mnt/d'
```

---

[← Step 2: Partition Storage](2-partition.md) | [Next: Step 4 — Boot & Recovery →](4-boot-and-recovery.md)
