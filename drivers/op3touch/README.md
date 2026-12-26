# op3touch.sys: touch screen, keys, alert slider

Clean-room ARM32 WDM HID minidriver for the OnePlus 3 on Windows 10 Mobile `10.0.14393.953`: `S3718AR` touch, Back and Search (`S1302`), Home (`FPC1020`), key backlight, alert slider, key vibration, USB cable detection and sleep of the UFS disk link.

**Status:** in daily use on one phone. Touch, keys, slider and key vibration are confirmed by hand.

> **Before using this version with a boot image from this repository:** the disk link sleep (`op3_ufs_hib.inc.c`) needs an image that keeps the UFS reference clock on during standby. Use [boot/grand_master_v3](../../boot/grand_master_v3/README.md), not v2. The prebuilt driver of release `v1.0.0` does not contain this part.

## Alert slider

| Position | Profile | `RingerVibrateState` | `RingerOn` |
|---|---|---|---|
| top | silent | 0 | 0 |
| middle | vibrate | 1 | 0 |
| bottom | ring and vibrate | 3 | 1 |

The driver sets the ringer profile itself: two registry values and the WNF notification `0x418A063EA3BC6C75`, the same steps as `Shell_SetRingerVibrateState` in `ShellChrome.dll`. Media volume is not touched. The profile is set once per slider move and once at boot, so a profile chosen in Windows stays until the slider is moved. It takes up to about 0.3 s with the screen on and 3 s with the screen off. `RingerOn` of Bluetooth headsets is not changed.

Earlier versions sent a mute key instead, which also silenced music.

## Key vibration

Windows does not run the motor for these keys, so the driver asks for a pulse of 80 ms at 45 % through the vibrator interface. Change `KEY_PULSE_STRENGTH` and `KEY_PULSE_100NS` in `op3_key_haptics.inc.c`. Made for [op3haptics.sys](../op3haptics/README.md).

## Standby

- `op3_ufs_hib.inc.c` puts the UFS link to sleep in standby. On one phone the drain went from 8.8 to 5.5 % per hour (one run of 83 min).
- `op3_ufs_wake.inc.c` resets the disk controller when it does not answer after a wake.
- `op3_rpm_diag.inc.c` lowers the memory bus request in standby and records what keeps the phone awake.
- The hooks into the disk driver stay in place until shutdown, so `op3touch.sys` is never unloaded.

## Build and test

Needs `clang`, `lld-link`, `llvm-dlltool`, `python3`; the emulator tests also `pip install unicorn capstone pefile`.

```bash
bash drivers/op3touch/build_op3touch.sh op3touch.sys
python3 drivers/op3touch/tests/run_tests.py drivers/op3touch/op3touch.sys
cd drivers/op3touch && clang -O2 -fshort-wchar -Wall -Wextra -Werror -Wno-unused-function test_spb.c -o /tmp/test_spb && /tmp/test_spb
```

`run_tests.py` runs the built driver in an ARM emulator: slider, key vibration, Home button, thread and request lifetime, device removal, and the disk link sleep with the other processor stopped at every single instruction.

**Home button:** its sensor line stays high until the sensor is armed again. If a finger is still there at that moment, after Windows Hello or a long press, Home would stop working. The driver then arms the sensor again, once after 150 ms and then twice a second, until the finger is gone. A press is reported at once; only in the first 2 s after the display comes on it waits 0.3 s, because Windows Hello may be about to take the sensor.

## Key and NFC configurations

The driver adapts at start to the ACPI table:

| DSDT Config (`Device (TCHP)`) | `KeyTransport` | S1302 Back/Recents (`0x20`) | FPC1020 Home | NFC `PN548` (`0x28`) | Alert slider |
|---|---|---|---|---|---|
| **Legacy Non-NFC** (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=0`) | `1` | Legacy raw MMIO `0x075B6000` | Active | Disabled | Ringer profile |
| **Stage-1 Isolated NFC** (`OP3_TOUCHKEY_ENABLE=0, OP3_NFC_ENABLE=1`) | `0` | Disabled | **Active** (decoupled from S1302!) | Active (`\_SB.I2C8`) | Ringer profile |
| **Stage-2 Coexistence** (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=1, OP3_TOUCHKEY_SPB=1`) | **`2`** | **`SpbCx` `\_SB.I2C8`** (`\Device\RESOURCE_HUB\%08x%08x`, **0 MMIO on `0x075B6000`**, **0 `GCC_BLSP2_QUP2` writes**) | **Active** | **Active (`\_SB.I2C8`)** | Ringer profile |

## Key controller bus: binary-verified `SpbCx.sys` (`10.0.14393.953`) Contract (`op3_spb_s1302.inc.c`)
Verified directly against retail `SpbCx.sys` (`83,680 B`):
- **Connection Resource**: Parses `CmResourceTypeConnection (0x84)` (`Class=2 Serial`, `Type=1 I2C`, `IdLowPart`, `IdHighPart`; verified live on Run 135 `OP3T0001\LogConf\BootConfig` `u[0]=0x00000102`) and formats exact WDK `L"\\Device\\RESOURCE_HUB\\%08x%08x"` (`IdHighPart, IdLowPart`) without CRT `swprintf`.
- **Register Write (`op3_spb_s1302_write_reg`)**: 2-byte `IRP_MJ_WRITE (0x04)` via `IoBuildSynchronousFsdRequest`, setting `(irp->CurrentStackLocation - 1)->FileObject = ctx->fo` (`SpbCx!0x13C06..0x13C7C` direct `WdfDeviceEnqueueRequest`).
- **Repeated-START Read (`op3_spb_s1302_read_reg`)**: Atomic 2-transfer `IOCTL_SPB_EXECUTE_SEQUENCE (0x00041808)` (`METHOD_BUFFERED`, `OutputBufferLength == 0` per `SpbCx!0x169A2`, `Size == 0x20`, `Reserved == 0`, `TransferCount == 2`, `sizeof(entry) == 0x14`, `Transfers[0] = ToDevice(2) Simple(1) 1B`, `Transfers[1] = FromDevice(1) Simple(1) len`, `FileObject = ctx->fo`).
- **Zero Touch Jitter**: All SPB I/O runs strictly at `PASSIVE_LEVEL` in `op3_fpc_thread` (8 ms = 125 Hz cadence) — **never** inside `op3_poll_thread` (`LOW_REALTIME_PRIORITY` 0.5 ms S3718AR touch loop) and **never** under spinlocks. Lazy retry (up to 40 s) handles early boot ordering cleanly; `ObfDereferenceObject(fo)` cleans up on stop/remove.

## ACPI side of the shared bus (`op3_touch_spb_i2c8.asli` + `op3_nfc_touchkey_coexist.patch`)
- Pure `iasl` nested `#ifdef` / `#ifndef` macros (100% compatible with `build_sec_ae0.sh`'s direct `iasl -D ...` invocation).
- Mode 1 (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=0`): bit-identical to `unified_master_r128/dsdt_unified_r128.aml`.
- Mode 2 (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=1` without `OP3_TOUCHKEY_SPB`): compile-time `#error` safety guard.
- Mode 3 (`OP3_TOUCHKEY_ENABLE=1, OP3_NFC_ENABLE=1, OP3_TOUCHKEY_SPB=1`): `I2C8` is the sole `0x075B6000` owner; BOTH `TCHP` (`0x0020`) and `NFCD` (`0x0028`) share `\_SB.I2C8` at 400 kHz via `SpbCx` + `qci2c8996`; `TCHP._DEP` declares `\_SB.I2C8`; `op3_touch_probe.c` still powers `LDO13` (2.95 V) + resets S1302 (`GPIO 76`) + powers/resets FPC1020 without touching `0x075B6000`.
