# OnePlus 3 — Native Windows 10 Mobile (`op3w10m`)

Native 32-bit **Windows 10 Mobile (`10.0.14393.953`, HP Elite x3 FFU)** running directly on the **OnePlus 3** (`MSM8996` / Snapdragon 820, 6 GB RAM, 64 GB UFS) via a custom AArch32 UEFI bootshim (`grand_master_v2`), a unified 70-device ACPI DSDT + MCFG, clean-room ARM32 WDM drivers, and surgical binary patchers.

Windows 10 Mobile can be booted non-destructively via temporary `fastboot boot` (leaving Android's `boot` partition untouched), or optionally flashed to `boot` (`fastboot flash boot`) for standalone booting after backing up the stock `boot.img`. Zero proprietary Microsoft, Qualcomm, HP, or OnePlus binaries are committed to this repository.

**Installation Guide:** Start at [INSTALL.md](INSTALL.md) or go straight to [1. Backup](guide/1-backup.md) → [2. Partition](guide/2-partition.md) → [3. Install](guide/3-install.md) → [4. Boot & Recovery](guide/4-boot-and-recovery.md).

---

## Subsystem Status Matrix

All 16 hardware subsystems simultaneously start with `STATUS_SUCCESS (0x0)` on physical OnePlus 3 hardware (`grand_master_v2`, `152` Kernel-PnP `ID=218` completions, `0` new PnP errors, `27-for-27` consecutive live boots free of BugCheck `0x101`, `5` consecutive multi-boots without crash, `NO_MINIDUMP`).

The table below distinguishes **Kernel / PnP / ETW / Unicorn verification** (proven on live hardware) from **interactive physical hands-on checks** performed directly in the OS UI.

| # | Subsystem | Implementation | Kernel / PnP / ETW Status | Physical Hands-On Status |
| --- | --- | --- | --- | --- |
| 1 | **Core Stability & Multi-Boot** | `QcTree8996` CPU0 SMC affinity (`patch_qctree_cpu0.py`), `qcpmic8996` PMI8994 SID2 (`patch_qcpmic_sid2.py`), `OP3_TSENS_THERMAL=0` | **Verified** (`27/27` zero `0x101`, `5/5` multi-boots, `NO_MINIDUMP`) | **Confirmed** (standalone `boot` flash & interactive boots) |
| 2 | **Display, GPU & Sleep** | Adreno 530 native `1080×1920 @ 60 Hz`, DCS backlight, `S6E3FA3` sleep/wake (`GPIO 26` exclusive to `GPU0` + `SMPS5_A`), native 1080p UIX | **Verified** (`QCOM246F` `0x0`, `dwm.exe` + `starthost.exe`, 0 `GPIO 26` clobbers) | **Confirmed** (1080p Adreno UI); sleep/wake soak pending |
| 3 | **Touchscreen, Capacitive Keys, Home & Alert Slider** | Clean-room `op3touch.sys` (`drivers/op3touch/`): 10-slot `S3718AR` (`4319×7679` + `Prediction=1`), `S1302` Back/Search over `SpbCx I2C8`, `PMI8994 MPP4` key backlight, `FPC1020` Home, 3-pos Alert Slider -> ringer profile, key vibration, dynamic `USBIN` VBUS | **Verified** (`OP3T0001` `0x0`, `KeyTransport=2`, `BtnLedInit=0x80ec1103`, `FpcStage=2`, `FpcWakeRc=0`, `SliderPos=2`) | **Confirmed** (touch, Back/Home/Search, backlight, slider, key vibration) |
| 4 | **Windows Hello Fingerprint** | Clean-room `op3fpcwbdi.sys` (`drivers/op3fpcwbdi/`) + OP3-signed `fpctzapp.mbn` + `FPNT` (`ACPI\OP3F1020`) + GPIO 14 PEP fix | **Verified** (ETW `ID=1300` `BioServiceBiometricUnitConfigured`, retail WHQL `FpcSensorAdapter`/`FpcEngineAdapter`, `SelfTestRc=0`, `HpBridgeLastStatus=0`) | **Confirmed** (enrollment and sign-in) |
| 5 | **Wi-Fi (`QCA6174`) & Store** | 60 B `MCFG (0x0C000000)`, `PCI0`/`RP1 _S0W=0`, PERST pulse, Wi-Fi Direct, `WlanSvc`, `SWD\RADIO`, stock `wuauserv`/`UsoSvc`/`BITS`/`WLID2MSA` | **Verified** (`PCI\VEN_168C&DEV_003E` `0x0`, `WlanSvc` + `SWD\RADIO` live) | **Confirmed** (Wi-Fi & Microsoft Store working) |
| 6 | **Bluetooth (`QCA6174`)** | `BTH0` `UartSerialBus Rev=1` + `"DMSB"`/`"DMWE"` UART BAM/DMA fix (no 48 s TZ/XPU reset) + parameterized `nvm_tlv_3.2.bin` BD_ADDR patcher | **Verified** (`BTH0` `0x0`, zero 48 s reset) | Pending hands-on pairing / A2DP test |
| 7 | **Cellular Modem & RIL (Stage-2)** | OP3-signed `MPSS`/`MBA` + isolated `PLAT` (`sda17`) EFS (`QCREMOTEFS\FileBased=1`) + `IPA->BAMF` + `COEX` + Dual-SIM `QCMS\QCOM0EA0` + `CellMux`/`MSRil`/`RILAdaptation`/`QcTftpSvc` + CVD voice ACDBs | **Verified** (`QCMS\QCOM0EA0` #0/#1, `MODEM\MUX`, `MODEM\MSRIL` all `0x0`; `QcTftpSvc` + `RILAdaptation` running) | Pending hands-on SIM / LTE / voice call test |
| 8 | **GPS / GNSS** | `QCOM24B4` / `qcgnss` (`GUID_DEVINTERFACE_GNSS`) on OP3 `MPSS` | **Verified** (`QCOM24B4` `0x0`) | Pending outdoor satellite fix test |
| 9 | **NFC (`NXP PN548 / NQ220`)** | `ACPI\PN547\0` (`SkipFirmwareDownload=1`, `ProximitySvc`) coexisting on `SpbCx I2C8` (`0x075B6000`) with `S1302` | **Verified** (`ACPI\PN547\0` `0x0` simultaneously with `op3touch` `KeyTransport=2`) | Pending hands-on NFC tag test |
| 10 | **Dual Cameras & Flashlight** | `MMU5` (`0x00D60000` CPP SMMU) + `GPU0.AVS0`/`CHDV` (`KSCATEGORY_VIDEO_CAMERA`) + Rear 16 MP `IMX298` (colors, `BU63165` focus) + Front 8 MP `IMX179` patchers + `FLSH`/`LAMP` + PMI8996 flash patchers | **Verified** (`DISPLAY\QCOM_AVStream_8996`, `MMU5`, `IMX298`, `IMX179`, `FLSH`/`LAMP` all `0x0`) | **Confirmed** (rear and front camera, flashlight) |
| 11 | **Battery & RGB Charging LED** | Clean-room `op3batt.sys` v3 (`drivers/op3batt/`): TI `BQ27541` gauge + `PMI8994` RO Observer + top-left RGB LED (**Dash Charge 5V/4A intentionally OFF**) | **Verified** (`OP3BATT` `0x0`, `LedRc=0`, `LedState=2`, live SoC) | Pending charging % & RGB LED soak |
| 12 | **Dual-Role USB OTG v2** | `URS0` (`QCOM24B6`, 0 `PM02` ints, `_S0W=Zero`, 3-device `PEP0.LPCC`); defaulted to Function (`RoleSwitchMode=2`) | **Verified** (both USB Function `MTP`/`IpOverUsb` and xHCI USB 3.0 Host + Root Hub 3.0 live-proven) | **Confirmed** (mouse, flash drives, hub) with [op3usbc](drivers/op3usbc/README.md), experimental: an earlier version froze once on plugging in, not seen with this one |
| 13 | **Audio & Microphones** | `AUDD` + `MBHC` 3.5 mm jack + `TFA9890` bottom speaker (`op3_mi2s_acdb.py`) + `WCD9335` earpiece + Stage-2 voice & mic ACDB patchers | **Verified** (`AUDD` `0x0`; earpiece & TFA9890 speaker playback live-confirmed) | **Confirmed** (speaker/earpiece); mic & 3.5 mm headset pending |
| 14 | **Haptics & SLPI Sensors** | Clean-room `op3haptics.sys` (`drivers/op3haptics/`, ERM motor on `HWN1`) + `SCSS`/`SEN1` SLPI sensors with `qcSensorsDefaults.op3_v3.conf` (SSI_DEVINFO v3) | **Verified** (`HWN1` `0x0`, `SCSS`/`SEN1` `0x0`) | **Confirmed** (auto-rotate, proximity, key & fingerprint vibration). `op3haptics.sys` is experimental, see [its README](drivers/op3haptics/README.md) |
| 15 | **Venus HW Video & CPU P-States** | OP3-signed `qcvss8996.mbn` + Kryo CPU P-States (`EnableProcessorManagement=1`, `DisablePCE=0`, safe idle bitmasks); standby with the v3 image | **Verified** (`0x0`, zero idle watchdog regressions) | Standby works, one 83 min run used 5.5 % per hour; HW video pending |
| 16 | **HP Bloatware Removal & Branding** | Official `PackageManager.RemovePackageAsync` (`patchers/hp_debloat/`) + WDP post-debloat hardening + `DeviceTargetingInfo` branding (`patch_device_info.py`) | **Verified** (`12/12` HP+WinZip apps removed, `0` SRD rows, `6/6` OS families intact, `WebManagement.exe` starts `= 0`, `Model: Oneplus 3`) | **Confirmed** (`Model: Oneplus 3`, `Help Contacts`, clean Start Menu) |

---

## Critical Hardware & Safety Notes

1. **Dash Charge (5V/4A) is intentionally kept OFF.** `op3batt.sys` uses standard safe USB charging, live TI `BQ27541` fuel-gauge telemetry, and a read-only `PMI8994` observer. Never enable proprietary high-current VOOC/Dash handshaking without dedicated MCU thermal/watchdog validation.
2. **Standalone `boot` flash is optional.** Use `fastboot boot op3_w10m_grand_master_v2_unguarded.img` while testing so a reboot returns safely to Android / TWRP. Once verified (and after backing up stock `boot.img`), you can optionally run `fastboot flash boot op3_w10m_grand_master_v2_unguarded.img` for standalone booting without a PC — `recovery` (TWRP) stays untouched and `fastboot flash boot backup/boot.img` reverts at any time.
3. **Modem EFS isolation (`MainOS\DPP` + `PLAT` `sda17`).** Keep `QCREMOTEFS\FileBased=1` in both `Services` and `DriverDatabase` and never replace the `MainOS\DPP` volume reparse point (`Inode 40`) with a normal folder; Windows modem EFS stays isolated on `sda17` (`PLAT`) with zero writes to stock UFS modem partitions (`sdf1`/`sdf2`/`sde7`/`sdf3`/`sda2`).
4. **Strict in-place NTFS hive & SRD edits.** Never `mv` or unlink `SYSTEM`, `SOFTWARE`, or `StateRepository-Machine.srd` on NTFS; always overwrite strictly in-place (`cat new > target`) to preserve NTFS inodes and Security Descriptors. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the complete invariants.

---

## Repository Layout

```text
op3w10m/
├── boot/
│   ├── bootshim32/         # AArch32 UEFI SEC/DXE bootshim sources, linker script & base ACPI
│   ├── vec32/              # Exception vector stub & 8x8 bitmap font header
│   ├── grand_master_v2/    # All-in-one builder, 27 SHA-256-verified ACPI/patch layers & DSDT v2 DSL
│   └── grand_master_v3/    # v2 + standby, 4 CPU cores, NFC settings, rear focus (newest)
├── drivers/
│   ├── common/             # Text .def import tables (ntoskrnl, hal, hidclass, battc)
│   ├── op3touch/           # Clean-room WDM HID minidriver (S3718AR + S1302 SpbCx + FPC Home + Slider + Backlight)
│   ├── op3haptics/         # Clean-room WDM vibration motor driver (PMI8996 haptics, ERM)
│   ├── op3usbc/            # Clean-room WDM USB accessory (OTG) driver (FUSB301, 5 V)
│   ├── op3batt/            # Clean-room WDM Battery miniclass (TI BQ27541 + PMI8994 RO + RGB LED)
│   └── op3fpcwbdi/         # Clean-room WBDI Fingerprint driver (Windows Hello + FPC1020 QSEE bridge)
├── patchers/
│   ├── qctree_cpu0_fix/    # QcTree8996.sys -> bypass4_cpu0.sys (CPU0 SMC affinity + TZAPPS GUID)
│   ├── qcpmic_sid2_fix/    # qcpmic8996.sys -> pmi8994_sid2.sys (PMI8994 SPMI slave ID 2 fix)
│   ├── qcpep_op3/          # qcpep8996.sys power driver for the OnePlus 3 (required)
│   ├── pmi8996_flash/      # Flash LED on the PMI8996, without HP's battery driver
│   ├── gpu_venus_sleep/    # qcdxkm8996.sys: video decoder powers down (standby)
│   ├── usb_vbus/           # ufxsynopsys.sys: notice cable removal (standby)
│   ├── proximity/          # qcipcrouter8996.sys: proximity sensor during calls
│   ├── camera/             # Rear Sony IMX298 + Front Sony IMX179 driver patchers
│   ├── sensors/            # qcSensorsDefaults.op3_v3.conf
│   ├── bluetooth/          # Parameterized QCA6174 nvm_tlv_3.2.bin BD_ADDR patcher
│   ├── audio_acdb/         # TFA9890 MI2S speaker, WCD9335 mic & Stage-2 voice CVD ACDB patchers
│   ├── modem_gps/          # Split-MBN merger, PLAT EFS isolation & Stage-2 RIL/SIM hive scripts
│   ├── platform_hives/     # Standby (v3), NFC safety, RGB LED, USB OTG URS role, CPU P-States (v2) & Venus MBN merger
│   ├── hp_debloat/         # Official PackageManager live removal + WDP hardening + clean Start layout
│   └── device_info_brand/  # Device Information & Help Contacts branding script
├── tools/                  # GPT builder, NTFS/WOF extractors, hive replay, Unicorn emu_bcshow, PS1 helpers
├── docs/
│   └── ARCHITECTURE.md     # Deep-dive technical architecture & platform invariants
├── guide/                  # 4-step human installation guide (backup, partition, install, boot/recovery)
├── INSTALL.md              # Installation guide entry page
└── LICENSE                 # MIT License (clean-room code) + third-party non-redistribution notice
```

---

## Building Clean-Room Drivers

The clean-room ARM32 WDM drivers build with Clang + LLD (`clang`, `lld-link`, `llvm-dlltool`, `python3`). Release `v2.0.0` contains all five prebuilt; they need the v3 boot image:

```bash
bash drivers/op3touch/build_op3touch.sh     op3touch.sys
bash drivers/op3haptics/build_op3haptics.sh op3haptics.sys
bash drivers/op3usbc/build_op3usbc.sh       op3usbc.sys
bash drivers/op3batt/build_op3batt.sh       op3batt.sys
bash drivers/op3fpcwbdi/build_op3fpcwbdi.sh op3fpcwbdi.sys
```

To put a newer driver into an installed Windows, use [`install/update_driver.py`](install/update_driver.py).

To build the newest boot image, see [boot/grand_master_v3/README.md](boot/grand_master_v3/README.md). For rebuilding `grand_master_v2` boot images (requires your own legally extracted HP Elite x3 UEFI FD / ACPI tables and OnePlus 3 stock DTB / ramdisk / aboot in `PROPRIETARY_DIR`), see [guide/3-install.md](guide/3-install.md) and `boot/grand_master_v2/build_grand_master_v2.sh`.

---

## Credits & References

- **Author & Port Maintainer:** `chivchivooo` (`GitHub: chivchivooo` / `Discord: antimonarchist`)
- **Target OS Image:** Microsoft Windows 10 Mobile `10.0.14393.953` (HP Elite x3 FFU — user-supplied, not distributed here)
- **Upstream Community References & Tooling:**
  - `w10m-alioth-liveboot` (`hivedit.py` in-place `regf` hive helper reference)
  - Project Mu / `Mu-Silicium` (`mkbootimg.py` reference)
  - LLVM/Clang, LLD, ACPICA (`iasl` / `acpiexec`), Capstone, Unicorn Engine, `python-registry`

---

## Legal Notice

All original C, ARM/Thumb assembly, ACPI ASL/ASLI, Python, Bash, and PowerShell code in this repository is licensed under the [MIT License](LICENSE). **No proprietary binaries, firmware blobs, registry hives, or OS images from Microsoft, Qualcomm, HP, or OnePlus are included in this git repository.** Users must extract required stock OS and firmware files from devices and software they legally own.
