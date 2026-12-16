# OnePlus 3 W10M — Stage-2 NFC + Capacitive Keys (`SpbCx` `\_SB.I2C8`) Coexistence & Edge-Only Alert Slider Mute (`op3touch_spb_slider.sys`)

## 1. Overview & 3-Mode Auto-Detection
`op3touch_spb_slider.sys` is a single drop-in ARM32 WDM HID minidriver (zero tracked repo edits; generated from `op3touch_spb_slider.patch` + `op3_spb_s1302.inc.c` + `op3_slider_mute.inc.c`) that automatically adapts at `IRP_MN_START_DEVICE` to all three DSDT configurations:

| DSDT Config (`Device (TCHP)`) | `KeyTransport` | S1302 Back/Recents (`0x20`) | FPC1020 Home | NFC `PN548` (`0x28`) | Alert Slider |
|---|---|---|---|---|---|
| **Legacy Non-NFC** (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=0`) | `1` | Legacy raw MMIO `0x075B6000` | Active | Disabled | Telemetry + Edge Mute |
| **Stage-1 Isolated NFC** (`OP3_TOUCHKEY_ENABLE=0, OP3_NFC_ENABLE=1`) | `0` | Disabled | **Active** (decoupled from S1302!) | Active (`\_SB.I2C8`) | Telemetry + Edge Mute |
| **Stage-2 Coexistence** (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=1, OP3_TOUCHKEY_SPB=1`) | **`2`** | **`SpbCx` `\_SB.I2C8`** (`\Device\RESOURCE_HUB\%08x%08x`, **0 MMIO on `0x075B6000`**, **0 `GCC_BLSP2_QUP2` writes**) | **Active** | **Active (`\_SB.I2C8`)** | Telemetry + Edge Mute |

## 2. Binary-Verified `SpbCx.sys` (`10.0.14393.953`) Contract (`op3_spb_s1302.inc.c`)
Verified directly against retail `SpbCx.sys` (`83,680 B`):
- **Connection Resource**: Parses `CmResourceTypeConnection (0x84)` (`Class=2 Serial`, `Type=1 I2C`, `IdLowPart`, `IdHighPart`; verified live on Run 135 `OP3T0001\LogConf\BootConfig` `u[0]=0x00000102`) and formats exact WDK `L"\\Device\\RESOURCE_HUB\\%08x%08x"` (`IdHighPart, IdLowPart`) without CRT `swprintf`.
- **Register Write (`op3_spb_s1302_write_reg`)**: 2-byte `IRP_MJ_WRITE (0x04)` via `IoBuildSynchronousFsdRequest`, setting `(irp->CurrentStackLocation - 1)->FileObject = ctx->fo` (`SpbCx!0x13C06..0x13C7C` direct `WdfDeviceEnqueueRequest`).
- **Repeated-START Read (`op3_spb_s1302_read_reg`)**: Atomic 2-transfer `IOCTL_SPB_EXECUTE_SEQUENCE (0x00041808)` (`METHOD_BUFFERED`, `OutputBufferLength == 0` per `SpbCx!0x169A2`, `Size == 0x20`, `Reserved == 0`, `TransferCount == 2`, `sizeof(entry) == 0x14`, `Transfers[0] = ToDevice(2) Simple(1) 1B`, `Transfers[1] = FromDevice(1) Simple(1) len`, `FileObject = ctx->fo`).
- **Zero Touch Jitter**: All SPB I/O runs strictly at `PASSIVE_LEVEL` in `op3_fpc_thread` (8 ms = 125 Hz cadence) — **never** inside `op3_poll_thread` (`LOW_REALTIME_PRIORITY` 0.5 ms S3718AR touch loop) and **never** under spinlocks. Lazy retry (up to 40 s) handles early boot ordering cleanly; `ObfDereferenceObject(fo)` cleans up on stop/remove.

## 3. Edge-Only Alert Slider HID Consumer Mute (`0x0C:0xE2`) (`op3_slider_mute.inc.c`)
- **Hardware Position Note (OP3 DTB `op3_dtb00.dts` L6336–6364 + `op3_stock_kernel.bin` + Run 121–130 live telemetry)**:
  - **Top = Silent**: `OP3_SLIDER_POS_MUTE = 1U` (PM8994 GPIO 6, `PPID 0x00C5`, `tristate,gpio_key1`, active-low `(0,1,1)`).
  - **Middle = Priority**: `OP3_SLIDER_POS_DND = 2U` (PM8994 GPIO 4, `PPID 0x00C3`, `tristate,gpio_key2`, active-low `(1,0,1)`).
  - **Bottom = Ring / All**: `OP3_SLIDER_POS_NORMAL = 3U` (PM8994 GPIO 5, `PPID 0x00C4`, `tristate,gpio_key3`, active-low `(1,1,0)`).
- **Edge-Only Guarantees**:
  - **NEVER fires on boot** (regardless of whether the slider starts in Silent `1`, Priority `2`, or Ring `3`).
  - Fires ONE 60 ms press+release HID Consumer Mute (`0x0C:0xE2`) pulse **ONLY** on live debounced physical transitions into or out of Silent (`OP3_SLIDER_POS_MUTE == 1`). Priority (`2`) <-> Ring (`3`) and transient mid-slide `UNKNOWN (0)` / `UNCONFIGURED (4)` never fire.
- **Zero Volume-Button Conflict**: Emitted in a dedicated Top-Level Collection (`Usage Page 0x0C Consumer`, `Usage 0x01 Consumer Control`, `Report ID 5`, `Usage 0xE2 Mute`, 71-bit pad = exact 10 B `REPORT_BYTES`) matching `input.inf` (`HID_Raw_Inst.NT`, `Status=0`), leaving `buttonconverter.sys` (`0x01:0x0D`) and `ACPI0011` (`BTNS`) Vol+/Vol- 100% untouched.

## 4. Stage-2 ACPI Coexistence (`op3_touch_spb_i2c8.asli` + `op3_nfc_touchkey_coexist.patch`)
- Pure `iasl` nested `#ifdef` / `#ifndef` macros (100% compatible with `build_sec_ae0.sh`'s direct `iasl -D ...` invocation).
- Mode 1 (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=0`): bit-identical to `unified_master_r128/dsdt_unified_r128.aml`.
- Mode 2 (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=1` without `OP3_TOUCHKEY_SPB`): compile-time `#error` safety guard.
- Mode 3 (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=1, OP3_TOUCHKEY_SPB=1`): `I2C8` is the sole `0x075B6000` owner; BOTH `TCHP` (`0x0020`) and `NFCD` (`0x0028`) share `\_SB.I2C8` at 400 kHz via `SpbCx` + `qci2c8996`; `TCHP._DEP` declares `\_SB.I2C8`; `op3_touch_probe.c` still powers `LDO13` (2.95 V) + resets S1302 (`GPIO 76`) + powers/resets FPC1020 without touching `0x075B6000`.
