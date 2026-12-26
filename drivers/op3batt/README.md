# OnePlus 3 W10M Battery / Fuel Gauge / Charging Fix (`op3batt.sys`)

Native ARM32 Windows 10 Mobile (`10.0.14393.953`) WDM Battery Miniclass Driver for the OnePlus 3 (`MSM8996`), linking inbox **`BATTC.SYS`** directly on a zero-DSDT-change **`ROOT\OP3BATT\0000`** device.

**Battery/charger/fuel-gauge telemetry is strictly 100% READ-ONLY** — zero writes to any charger, VREG, or fuel-gauge configuration register; stock OP3 `3000 mAh` / `3.85 V` nominal (`11550 mWh`) parameters; **zero `boot.img` / DSDT changes required**. **v3** adds a verified two-tier physical RGB charging LED controller (Tier 1 `HWN0` IOCTL with exact `qcbattmngr8996` packet + step diagnostics -> Tier 2 automatic direct PMI8994 SPMI fallback strictly on `0x03B1..0x03B3` + `0x03D0`).

---

## 1. Root Cause Analysis (Hardware, DSDT & Binary Proofs)

1. **Why Battery Is Missing Today (Run 116 `SYSTEM.replayed`)**:
   - `dsdt_bt_rev1.dsl` omits HP Elite x3's `PMBT` (`QCOM2453`) and `PMBM` (`QCOM2452`) and has no `PNP0C0A` ACPI battery device.
   - `ControlSet001\Control\DeviceClasses\{72631e54-78a4-11d0-bcf7-00aa00b7b32a}` (`GUID_DEVICE_BATTERY`) does not exist in Run 116 `SYSTEM.replayed`.
   - Windows `powernotif.dll` (`svchost.exe -k WPNoNetwork`), `CAD.sys` (`ROOT\CAD\0000`), inbox `BATTC.SYS`, and `Battfltr.sys` (`Class {72631e54-78a4-11d0-bcf7-00aa00b7b32a}` `UpperFilters = ['battfltr']`) are ALREADY installed on MainOS (`sda16`).

2. **Why HP `PMBT`/`qcbattmngr8996.sys` (Option A) Is Unsafe & Rejected**:
   - OP3 live DTB (`qcom,fg`) sets `oem,use_external_fg` and delegates SOC/voltage/current/temperature to an external **TI `BQ27541`** fuel gauge at 7-bit I2C `0x55` on **BLSP1 QUP6 (`0x0757A000`)**.
   - HP's `qcbattmngr8996.sys` requires HP's external IC `PEIC` (`QCOM24D6`, `I2C7@0x1D`), `ADC1`, HP's `4150 mAh` battery profile, and actively writes PMI8994 SMBCHG charger registers tailored for HP Elite x3 hardware (safety hazard on OP3).

3. **Why ACPI `PNP0C0A`/`CmBatt.sys` via `GenericSerialBus` on `I2C6` (Option B) Is Rejected**:
   - Retail `qci2c8996.sys` has **zero `GenericSerialBus` / `OpRegion` support** (`tmp_live_artifacts\op3_platform_20261213\battery\README.md`).
   - Would also require editing `op3_audio.asli` (`AUDD` GPIO 28), `PEP0.BSRC`, and adding `BAM3` (shared with live Bluetooth `UAR2`), and still cannot distinguish "plugged in & 100% full (0 mA)" from "discharging" without PMI8994 charger status.

4. **Why Native `op3batt.sys` Linking Inbox `BATTC.SYS` on `ROOT\OP3BATT\0000` (Option C) Is Optimal**:
   - Disassembling retail MainOS `BATTC.SYS` (`BatteryClassInitializeDevice` `@ 0x16030`, `BatteryClassIoctl` `@ 0x16480`, `BatteryClassUnload` `@ 0x162e0`, `BatteryClassWorker` `@ 0x16d2c..0x17838`) and `CmBatt.sys` (`@ 0x17950`) proves:
     - `BATTERY_MINIPORT_INFO_V1_1` (`0x2C` bytes, `MajorVersion=1, MinorVersion=1`) registers `GUID_DEVICE_BATTERY` (`{72631e54-78a4-11d0-bcf7-00aa00b7b32a}`) and `GUID_DEVICE_ENERGY_METER` (`{e849804e-c719-43d8-ac88-96b894c191e2}`) directly on ANY PnP PDO (`+0x20 Pdo`, `+0x28 Fdo`), with **zero ACPI dependency**.
     - `Enum\ROOT\SYSTEM\0000`, `Enum\ROOT\KDNIC\0000`, `Enum\ROOT\umdf2\FusionV2`, and `Enum\ROOT\hp_iris_umdf\0001` all start cleanly (`ID=218 Status=0x0`) purely from `ControlSet001\Enum\ROOT` in Run 116 `trace.csv` without `boot.img` / DSDT edits.
     - Disassembling `Battfltr.sys` (`PAGE 0x3000..0x33d8`) proves it is a 100% transparent WDF passthrough (`WDF_REQUEST_SEND_OPTION_SEND_AND_FORGET`) whenever `\??\C:\Dpp\Microsoft\BatteryFixedPercent.txt` is absent.
     - BCD already has `nointegritychecks (16000048) = 1` and `testsigning (16000049) = 1` (same as `op3touch.sys`).

---

## 2. Hardware Architecture & Safety Guarantees

### 2.1 Primary Fuel Gauge: TI `BQ27541` @ `0x55` on BLSP1 QUP6 (`0x0757A000`)
- **Clocks** (verified from MSM8996 `msm-clocks-hwio-8996.h` & `clock-gcc-8996.c`):
  - `GCC_PHYS = 0x00300000` (`0x54000` bytes)
  - `GCC_BRANCH_ENA_VOTE (0x52004)` bit 17 (`BLSP1 AHB`, write-only-if-0; already `1` in Run 116)
  - `GCC_BLSP1_AHB_CBCR = 0x17004`, `GCC_BLSP1_QUP6_I2C_APPS_CBCR = 0x23008`, `GCC_BLSP1_QUP6_I2C_APPS_CMD_RCGR = 0x23020`
  - Every QUP6 MMIO access is gated by checking `CLK_OFF (bit 31) == 0` on BOTH `BLSP1_AHB_CBCR` and `QUP6_I2C_CBCR`.
- **TLMM Pins** (verified from MSM8996 `pinctrl-msm8996.c`):
  - `GPIO 27` (`0x0102B000`): `blsp_i2c6_sda` (`FUNC=3`, `0x0F`, 2mA, pull-up)
  - `GPIO 28` (`0x0102C000`): `blsp_i2c6_scl` (`FUNC=3`, `0x0F`, 2mA, pull-up)
  - Initial `Gpio27Before`/`Gpio28Before` recorded on startup; self-healed before I2C reads if anything alters mux (`PinHeals`).
- **Strictly Read-Only Standard Commands (`0x55`, 100 kHz, `>=150 us` `t_BUF`)**:
  - `0x06` `Temperature` (`0.1 K`), `0x08` `Voltage` (`mV`, valid `2500..4600`), `0x0A` `Flags` (`DSG`/`FC`), `0x10` `RemainingCapacity` (`mAh`), `0x12` `FullChargeCapacity` (`mAh`, valid `500..6000`), `0x14` `AverageCurrent` (signed `int16 mA`, `+` chg / `-` dsg, valid `±8000`), `0x2A` `CycleCount`, `0x2C` `StateOfCharge` (`0..100 %`), `0x3C` `DesignCapacity` (`mAh`, fallback `3000 mAh` = `11550 mWh`).
  - **Zero** access to I2C `0x26` (Dash MCU) or `0x51` (EEPROM), zero `Control()` subcommands, zero Flash/calibration writes.

### 2.2 Charger Online / Charging / Fallback: PMI8994 Read-Only SPMI Observer
- Maps `SPMI CORE` (`0x0400F000`, `PAGE_READONLY | PAGE_NOCACHE`) transiently at init only to resolve APIDs, then maps `OBSRVR` (`0x04C00000 + 0x8000*apid`) issuing **only `EXT_READL` (`opcode = 1`)** for all battery/charger/FG peripherals.
- **Zero SPMI channel overlap with `op3touch.sys`**:
  - Does **NOT** touch `PPID 0x0213` (`USBIN`, owned by `op3touch.sys`), `PPID 0x02A3` (MPP4 button LED, owned by `op3touch.sys`), or `PPID 0x00C3..0x00C5` (alert slider).
  - Does **NOT** touch `0x0400A000` (TZ XPU SPMI Owner Table); `0x04400000` (`SPMI CHNLS`) is mapped **exclusively** for the 4 verified PMI8994 RGB LED peripherals (`0x03B1..0x03B3`, `0x03D0`) used by Tier 2 fallback.
- Dedicated read-only peripherals (verified from `qpnp-smbcharger.c`, `qpnp-fg.c`, and OP3 DTB):
  - `PPID 0x0216` (`SMBCHG_MISC`): `+0x10 RT_STS` `BIT(0) = POWER_OK` (real-time switcher online), `+0x08 IDEV_STS` (diagnostic).
  - `PPID 0x0210` (`SMBCHG_CHGR`): `+0x10 RT_STS` (`BIT(7) = BAT_TCC_REACHED`, `BIT(1) = CHG_INHIBIT` -> FULL), `+0x0E CHGR_STS` (`BIT(3) = CHG_HOLD_OFF`, `[2:1] = CHG_TYPE`: `0=NOT_CHG`, `1=PRE`, `2=FAST`, `3=TAPER`).
  - `PPID 0x0212` (`SMBCHG_BAT_IF`): `+0x08 BAT_PRES_STATUS` (`BIT(7) = BAT_PRES`).
  - `PPID 0x0240` (`FG_SOC`): `+0x09 SOC_MONOTONIC_SOC` (`0..255` seamless fallback if `BQ27541` fails >3 consecutive polls).
- **Spurious-Shutdown Safety**: `BATTERY_CRITICAL (0x08)` is ONLY asserted on a fresh, valid hardware reading when unplugged AND `soc <= 3%` AND `volt_mv < 3450 mV` — a transient I2C/SPMI glitch can never trigger an accidental Windows low-battery shutdown.

### 2.3 Two-Tier Physical RGB Charging LED (Tier 1 `HWN0` IOCTL -> Tier 2 Direct PMI8994 SPMI Fallback) — **UPDATED IN v3!**
- **Run 125 / 129 / 130 Root-Cause Diagnosis (`LedRc = 0xC0000001`, `STATUS_UNSUCCESSFUL`)**:
  - Full disassembly across `mshwnclx.sys` (`0x10003000..0x10004e68`), `qchwnled8996.sys` (`0x401c24..0x404274`, `0x40910c..0x409550`), `qcpmic8996.sys` (`0x408a78..0x40ad70`, `0x41dcf8..0x41eae8`, `0x4384e4`), and `qcbattmngr8996.sys` (`0x41b7e0..0x41ba80`) confirmed that `op3batt` v2's `IOCTL_HWN_SET_STATE` (`0x00228000`), `0x30`-byte struct layout, and `GUID_DEVINTERFACE_HWN_LED` open flow match retail W10M ABI (`mshwnclx` device count = `3` from `HWN0.HWNL[1]`).
  - `0xC0000001` is returned inside `qchwnled!0x401c80 -> 0x4026c8 -> qcpmic8996!0x40ac1c/0x40ad34` (`PM_LPG_PWM_VALUE` / `PM_LPG_ENABLE_CONTROL`, which map any non-zero `pm_err_flag_type` — e.g. `0x18` LPG-not-initialized or SPMI error — to `STATUS_UNSUCCESSFUL`), and persisted even in Run 130 with `qcpmic8996.pmi8994_sid2.sys` live.
- **v3 Two-Tier Solution (strictly `PASSIVE_LEVEL`, transition-gated, zero persistent `HWN0` handle)**:
  - **Tier 1 (`LedMode = 1`) — Official `HWN0` (`ACPI\QCOM24A3\0`) IOCTL**: Matches `qcbattmngr8996!0x41b874..0x41ba74` verbatim (`IOCTL_HWN_SET_STATE = 0x00228000`, `HwNCycleCount = 0x3B9ACA00`, `HwNIntensity = 50`, `FileObject = NULL` so `mshwnclx!0x10004d50` keeps LED lit after `ObfDereferenceObject`), recording `LedHwnRc` + `LedHwnStep` (`1..6`).
  - **Tier 2 (`LedMode = 2`) — Automatic Direct PMI8994 SPMI Fallback**: Fires **ONLY if Tier 1 returns `!NT_SUCCESS`**. Uses the live-proven per-APID `OBSRVR` (`0x04C00000`) + `CHNLS` (`0x04400000`) sequence from `op3_btn_backlight.inc.c` (17-for-17 live PASS, zero `0x0400A000` access), strictly restricted to the 4 OP3 DTB PMI8994 SID 3 LED peripherals after `PERPH_TYPE` cross-validation:
    - `PPID 0x03B1` (`pwm@b100`, LPG Ch 0 -> Blue, `RGB_EN_CTL` `0x20`)
    - `PPID 0x03B2` (`pwm@b200`, LPG Ch 1 -> Green, `RGB_EN_CTL` `0x40`)
    - `PPID 0x03B3` (`pwm@b300`, LPG Ch 2 -> Red, `RGB_EN_CTL` `0x80`)
    - `PPID 0x03D0` (`qcom,leds@d000`, `RGB_LED`: `SRC_SEL +0x45 = 0x01`, `ATC_CTL +0x47`, `EN_CTL +0x46`)
  - Emits the exact Unicorn-verified `qcpmic8996` (`0x42fe40` / `0x41dcf8..0x41eae8`) + `qchwnled8996` (`0x40410c..0x404272`) register sequence (`+0x40=0x10`, `+0x41=0x33` 9-bit/19.2 MHz, `+0x42=0x01`, `+0x43=0x20` glitch-rm, 9-bit PWM `0x0100` [50%] with double-latch `+0x45/+0x44/+0x47=0x01`, `+0x46=0xC4` ON / `0x00` OFF). Never modifies PMI8994's 12 mA hardware current-sink limit.
- **State Machine (`op3b_desired_led_state`)**:
  - **Charging (`ac_online && !full`)**: Red ON (`HwNId=2` / `0x03B3` + `0x80`), Green/Blue OFF.
  - **Full (`ac_online && (soc >= 98% || FC/TCC/CHG_INHIBIT)`)**: Green ON (`HwNId=1` / `0x03B2` + `0x40`), Red/Blue OFF.
  - **Unplugged (`!ac_online`) or driver stop/remove**: All 3 channels OFF cleanly via active path.
  - Inactive channels are ALWAYS turned OFF before the active channel is turned ON (zero dual-color flash).

### 2.4 Polling
- Full poll (gauge and charger): every 5 s, every 60 s on battery with the display off, every 1 s three times after the start and after the cable came or went.
- In between only the cable (`0x21610` bit 0, one register read): every 0.3 s, every 3 s on battery with the display off. A change starts a full poll at once, so Windows and the LED follow the cable quickly.

### 2.5 Diagnostic Breadcrumbs (`HKLM\SYSTEM\CurrentControlSet\Services\op3batt\Parameters`)
- Zero steady-state `ZwFlushKey` spam: writes only on init (`Stage=1/2/3`, `ClkBlsp1Before`, `Gpio27Before`, `Gpio28Before`, `QupInitRc`, `PmiChgrApid`, `PmiBatIfApid`, `PmiMiscApid`, `PmiFgApid`, `LedRgbApid`, `LedLpgApids`, `LedRgbType`, `BattClassRc`), on actual `PowerState` / `Soc` / `Source` transitions, and on LED transitions (`LedState`, `LedMode`, `LedRc`, `LedHwnRc`, `LedHwnStep`, `LedSpmiRc`, `LedUpdates`, capped at 64 updates).

---

## 3. Offline Verification Summary

| Check | Result |
|---|---|
| `build_op3batt.sh` (WSL `clang --target=thumbv7-pc-windows-msvc -mcpu=cortex-a15 -O2 -Wall -Wextra -Werror` + `lld-link /driver /driver:wdm`) | **PASS** — `op3batt.sys` v3 (`28,672 B`), `0` warnings, `CheckSum=0x00010270`, `SHA-256=b651a62e…` |
| `verify_op3batt.py` (PE/reloc/import/disasm/hardware-safety audit) | **PASS** — `IMAGE_SCN_MEM_NOT_PAGED` on `.text`/`.rdata`, `167` `THUMB_MOV32` relocs (`0` page straddles), `34/34` imports verified against retail `ntoskrnl.def`/`hal.def`/`battc.sys`, `0` VFP/NEON, `0` `LDREX`/`STREX`, `0` `0x0400A000`/`0x0213`/`0x02A3`/`0x26`/`0x51`, `0x04400000` strictly LED-only (`0x03B1..0x03B3`, `0x03D0`), 4B-aligned stack/KEVENT, Tier 1 `HWN0` (`0x00228000` + `0x3B9ACA00`) + Tier 2 SPMI verified |
| `test_op3batt.c` (`gcc -std=c11 -O2 -Wall -Wextra -Werror` against shared `op3batt_logic.h`) | **PASS** — **14/14** unit tests (BATTC ABI + BQ27541/PMI8994 logic + Tier 1 HWN0 ABI + **Tier 2 PMI8994 direct RGB/LPG register-bank simulation**) |
| `stage_op3batt_hive.py` (against Run 116 `SYSTEM.replayed`) | **PASS** — `regf` checksum + `seq1==seq2` valid, size unchanged, exact `Services\op3batt` & `Enum\ROOT\OP3BATT\0000`, idempotent on double-run |
| `stage_op3batt.sh` (`sh -n`, LF-only, uppercase `Windows/System32/Drivers`, `MOCK_NO_MOUNT=1`) | **PASS** — full stage + **`--driver-only` (zero `SYSTEM` hive touch)** + `--rollback` verified, NTFS inode preserved, RO SHA-256 verified |

---

## 4. TWRP 3.7.0 Staging & Rollback Procedure

### Fast Upgrade (v2 -> v3 on existing Run 120–131 MainOS where `op3batt` is already registered — ZERO `SYSTEM` hive touch!)
```powershell
adb push drivers/op3batt/op3batt.sys /tmp/op3batt.sys
adb push drivers/op3batt/stage_op3batt.sh /tmp/stage_op3batt.sh
adb shell "sh /tmp/stage_op3batt.sh --driver-only"
```
Expected output: `OP3BATT_DRIVER_ONLY_OK sys=b651a62e397f7feaccf5257c1dcf515be499c1bb6af85f4033577e097472d09d` (WOF-safe `.tmp`+`mv`, RO SHA-256 verified, leaves `sda16` cleanly unmounted and `SYSTEM` hive 100% untouched).

### Full Fresh Install (if `op3batt` is not yet in `SYSTEM`)
```powershell
python drivers/op3batt/stage_op3batt_hive.py patch <SYSTEM.replayed> <SYSTEM.op3batt>
adb push drivers/op3batt/op3batt.sys /tmp/op3batt.sys
adb push <SYSTEM.op3batt> /tmp/SYSTEM.op3batt
adb push drivers/op3batt/stage_op3batt.sh /tmp/stage_op3batt.sh
adb shell "sh /tmp/stage_op3batt.sh"
```
Expected output: `OP3BATT_STAGE_OK sys=b651a62e... hive=... inode=...`.

### Live Verification Checklist (after booting any current master boot image — zero `boot.img` edits!)
- `OP3Trace.etl`: `ROOT\OP3BATT\0000` `ID=218 Status=0x0` (and `op3batt.sys` + `battc.sys` + `Battfltr.sys` loaded cleanly).
- `SYSTEM.replayed`:
  - `ControlSet001\Control\DeviceClasses\{72631e54-78a4-11d0-bcf7-00aa00b7b32a}\##?#ROOT#OP3BATT#0000#{72631e54-78a4-11d0-bcf7-00aa00b7b32a}` present!
  - `ControlSet001\Services\op3batt\Parameters`: `Stage=3`, `BattClassRc=0`, `QupInitRc=0`, `Source=1` (BQ27541), real `Soc`/`VoltMv`/`CurrMa`/`Temp01K`/`PowerState`, **`LedRc=0`**, **`LedMode=1` (`HWN0`) or `2` (Direct PMI8994 SPMI)**, **`LedState=2` (Green Full) or `1` (Red Charging)**, **`LedUpdates>=1`**, plus `LedHwnRc`/`LedHwnStep`/`LedSpmiRc`/`LedRgbApid`/`LedLpgApids`/`LedRgbType`!
- Screen/camera check: W10M status bar top-right battery icon shows live charge level & physical OnePlus 3 top-left RGB LED lights **Green** when full (`>=98%`/`FC`) or **Red** while charging!

### Instant Rollback (inside TWRP 3.7.0)
```powershell
adb shell "sh /tmp/stage_op3batt.sh --rollback"
```
Restores `SYSTEM.pre_op3batt` strictly in-place (preserving NTFS inode & SD) and removes `Windows\System32\Drivers\op3batt.sys`.
