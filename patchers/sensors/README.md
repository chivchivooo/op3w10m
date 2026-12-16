# OnePlus 3 SLPI Sensors Fix (Run 111 `ACPI\QCOM2495` SurpriseRemoval `+0.858 s`)

## 1. Executive Summary
In Run 111 (and Runs 113/114), **SLPI (`ACPI\QCOM24C1`, OnePlus 3 `qcslpi8996.mbn`) ALREADY booted cleanly, raised `SCSS` RPE events, connected over GLink/IPC_ROUTER/QMI to Windows `qcSensors8996.dll`, and exchanged `SNS_REG` messages!**

The sole reason `ACPI\QCOM2495` (`qcSensors8996.dll`, `WUDFHost.exe`) suffered `Kernel-PnP ID=830` SurpriseRemoval `+0.858 s` after starting (`t=16.6762 s`, 0 `{ba1bb692-...}` sensor interfaces) is a **compile-time behavioral difference between HP Elite x3's `qcslpi8996.mbn` and OnePlus 3's `qcslpi8996.mbn`**:

- **HP Elite x3 `qcslpi8996.mbn` (`PT_LOAD[10]` `0xb2132c44..0xb2132cd0`)**: Checks `grp 23[0]` (`maj_ver == 1`) and **skips SSI autodetect**, using static `grp 23/38/57` directly.
- **OnePlus 3 `qcslpi8996.mbn` (`PT_LOAD[10]` `0xb2134808..0xb21348cc`)**: Compiled **WITHOUT** the `maj_ver == 1` static shortcut. Upon reading `grp 23`, it **unconditionally enters `AUTODETECT` (`init_state = 2`)**, requests all 10 `SSI_DEVINFO` groups (`grp 24..30, 51..53`), probes every entry, and then **overwrites `grp 23` (`0xa82`), `grp 38` (`0xa83`), and `grp 57` (`0xbea`) via QMI `SNS_REG_GROUP_WRITE` (`0xb2135000`)** with `buf[0]=0x00, buf[1]=0x02` (`maj_ver=0, min_ver=2`) plus only the sensors that passed `ddf_probe()`.

Because Run 111's `qcSensorsDefaults.conf` (`:version 0x00100002`) populated static `grp 23` but left **`grp 24..27` (`SSI_DEVINFO`) all zeros**, OP3 SLPI probed **0 sensors** and overwrote `grp 23/38/57` in `SOFTWARE` with `00 02 00 00...` (wiping all 5 UUID slots). Immediately afterward, `qcSensors8996.dll` (`0x10005a44`) scanned `grp 23`, found `0` non-zero UUIDs across all 8 Windows sensor classes (`sensor_count == 0`), and called **`WdfDeviceSetFailed(g_Device, WdfDeviceFailedNoRestart)` at `0x10004a62`**, triggering `Kernel-PnP ID=830` SurpriseRemoval.

## 2. The Fix (Single File, Zero Hive Edits!)
Replace **`C:\Windows\System32\qcSensorsDefaults.conf`** on `MainOS` (`sda16`) with [`qcSensorsDefaults.op3_v3.conf`](qcSensorsDefaults.op3_v3.conf):

1. **Populates all 4 OP3 `SSI_DEVINFO` groups (`grp 24..27`, items `2000..2071`, `2100..2171`, `2200..2271`, `2300..2371`)** matching OnePlus 3's factory `persist/sensors/sns.reg` **1024/1024 bytes verbatim**:
   - `grp 24` (`2692`, `SSI_DEVINFO_ACCEL`): `min_ver=2`, STMicro **LSM6DS3 Accel** (`aa2ba909...`, SPI1 `0x1001` CS0, GPIO 117, `vdd=0x02`/`vddio=0x02` LVS2 1.8V) + OP3 secondary IMU fallback.
   - `grp 25` (`2693`, `SSI_DEVINFO_GYRO`): `min_ver=2`, STMicro **LSM6DS3 Gyro** (`aa2ba909...`, SPI1 `0x1001` CS0, GPIO 117, `vdd=0x02`/`vddio=0x02`) + secondary fallback.
   - `grp 26` (`2694`, `SSI_DEVINFO_MAG`): `min_ver=2`, MEMSIC **MMC34160PJ** (`b2073ea7...`, I2C3 `0x30`, polling, `vdd=0x93` LDO19 2.85V / `vddio=0x02` LVS2 1.8V) + AK09911 fallback.
   - `grp 27` (`2695`, `SSI_DEVINFO_PROX_LIGHT`): `min_ver=2`, secondary `0x60` SKU + Lite-On **LTR-559 ALS/Proximity** (`f839747a...`, I2C3 `0x53`, GPIO 120, `vdd=0x93`/`vddio=0x02`).
   - Verified 100% item-table coverage in `qcSensors8996.dll` `sns_reg_item_info[]` (`VA 0x1003b210`, 2385 items), including `vdd`/`vddio` (`2068..2071`, `2168..2171`, `2268..2271`, `2368..2371`, schema v2.39, offsets `+0x27`/`+0x28` and `+0x51`/`+0x52`) — **0 uncovered non-zero bytes**.
2. **Bumps `:version 0x00100003` (and all item versions to `0x00100003`)**:
   - `qcSensors8996.dll` `conf_init()` (`0x1000a48c`) -> `ParseConfFile` (`0x10009942`: `file_ver > reg_ver`) + `parse_item_line` (`0x10008cce`: `old_reg_ver < item_ver`) **automatically upgrades existing Run 111..115 `SOFTWARE` hives (`ConfFile1_Version = 0x00100002`) AND fresh HP FFU hives (`0x00010001`) on first boot with ZERO offline registry hive edits!**
3. **Eliminates the SLPI/WUDF startup race (`1900 = 0`, `1901 = 0`)**:
   - Setting `grp 23[0..1] = 00 00` causes `qcSensors8996.dll` `0x10005758` to poll `grp 23` every 100 ms (up to 2.0 s) until OP3 SLPI finishes probing `grp 24..27` (`~272 ms`, 7.3× below timeout) and atomically writes `00 02` + the live-probed OP3 sensors into `grp 23`.
   - The 4 OP3 slots in `grp 23` are also populated as a slow-boot fallback (`> 2.0 s`), and are atomically overwritten by SLPI on normal boot.
   - On Boot 2+, `ConfFile1_Version == 0x00100003` skips re-applying `conf`, leaving SLPI's live `00 02` + 4 sensors intact for instant `0 ms` startup.

## 3. Binary & Live-Telemetry Proof Summary
| Evidence | Location / VA | Verified Fact |
|---|---|---|
| Live Run 111 ETW & `SYSTEM.replayed` | `run111_live_master\SYSTEM.replayed`, `OP3Trace.etl` | `ACPI\QCOM24C1` `Status=0` (`t=6.80s`), SCSS RPE events (`qpc=8.8002s`, `9.0784s`); `{0a2f9134-0ea8-4c1e-a47e-18b53b65a8f6}` published on `ACPI#QCOM2495` (proving `sns_init()` returned `0`), then `Kernel-PnP ID=830` at `t=16.6762s` (`+0.858s`). |
| Live Run 111/113/114 `SOFTWARE.replayed` | `...\WUDF\Services\qcSensors\Parameters` | `ConfFile1_Version = 0x00100002`; 113/113 non-`grp 23/38/57` conf items applied verbatim; `grp 23/38/57` = `00 02 00 00...`; `grp 24..27` = all zeros. |
| `qcSensors8996.dll` (ARM32) | `0x10004186`, `0x10004a62`, `0x10005758`, `0x10005a44`, `0x10008b60`, `0x1000958c`, `0x1000a48c`, `0x1003b210` | `conf_init()` runs inside `sns_init()` (`0x1003450a`); `parse_item_line` uses `strtoul` + `_strtoui64` (full u64 hex); `0x10005758` retries 20×100ms while `grp23[0..1]==00 00`; `0x10005a44` checks 8 Windows Sensor GUIDs against `grp 23` non-zero UUID slots (`sensor_id` 0..4, 10..14, 20..24, 30..34, 40..44); `sensor_count==0` calls `WdfDeviceSetFailed(WdfDeviceFailedNoRestart)` at `0x10004a62`. |
| HP `qcslpi8996.mbn` (Hexagon V60) | `PT_LOAD[10]` `0xb2132c44..0xb2132cd0` | Checks `memb(r16+#0x0) == 1`; skips autodetect when `maj_ver == 1`. |
| OP3 `qcslpi8996.mbn` (Hexagon V60) | `PT_LOAD[10]` `0xb2134808..0xb21348cc`, `0xb21340d0..0xb213474c`, `0xb21351e0..0xb2135400` | Unconditionally enters `AUTODETECT`, reads 10 `SSI_DEVINFO` groups from table `0xb221ad10` (`0xa84..0xbcc`), reads `vdd`/`vddio` at `+0x27/+0x28` when `min_ver > 1`, probes via `ddf_probe()`, packs `grp 23/38/57` with `00 02` header, and writes via QMI `SNS_REG_GROUP_WRITE` (`0xb2135000`). |
| OP3 stock `persist/sensors/sns.reg` | `0x1700`, `0x1800..0x1b00` | `grp 23` starts with `00 02` + 4 sensors (`LSM6DS3` Accel/Gyro, `MMC34160PJ` Mag, `LTR-559` ALS/Prox); `grp 24..27` match our v3 conf 1024/1024 bytes. |

## 4. Offline Verification Results
- **`verify_sensors_fix.py`** (exact emulation of `qcSensors8996.dll` `ParseConfFile` + `ApplyParsedConf` + OP3 SLPI Hexagon autodetect packer + `0x10005a44` sensor check):
  - Tested against **Run 114 `SOFTWARE.replayed`**, **Run 113 `SOFTWARE.replayed`**, **Run 111 `SOFTWARE.replayed`**, and a **synthetic HP stock FFU (`0x00010001`)**:
  - **290/290 items applied, 0 errors**, `ConfFile1_Version -> 0x00100003`.
  - **`grp 24..27` match OP3 stock `sns.reg` 1024/1024 bytes verbatim.**
  - **`grp 23[0..1] == 00 00`** after `conf_init()` (cleanly engages `0x10005758` wait loop).
  - Emulated OP3 SLPI autodetect probes **4/4 OP3 chips in `272.0 ms`** (`< 2000 ms`), and its QMI-packed **`grp 23` matches OP3 stock `sns.reg` `grp 23` 256/256 bytes verbatim**.
  - Emulated `0x10005a44` detects **7/8 Windows Sensor classes** (`Accelerometer`, `Gyrometer`, `Compass/Mag`, `Proximity`, `AmbientLight`, `Inclinometer`, `Orientation`; only `Barometer` absent on OP3), so `WdfDeviceSetFailed` is never reached.
  - Boot 2 idempotency verified (`0` items overwritten, `grp 23` remains `00 02` + 4 live sensors).
- **`stage_sensors_v3.sh`** (TWRP 3.7.0 POSIX `/sbin/sh`, `/sbin/fsck.ntfs -d`, `/sbin/mount.ntfs -o rw/ro`, `MainOS -> /dev/block/sda16` & `/proc/mounts` guards, OP3 `qcslpi8996.mbn` preflight SHA-256 check, WOF-safe backup/replace, explicit `umount` + `trap - EXIT`):
  - `sh -n` syntax check **PASS**.
  - WSL `MOCK_NO_MOUNT=1` full test suite (`test_stage_mock.sh`): Initial stage **PASS**, idempotent re-stage preserving `.bak.r111` **PASS**, `--rollback` **PASS**, negative wrong-SLPI rejection **PASS**.

## 5. Exact TWRP 3.7.0 Staging & Rollback Commands
Push the two deliverables to `/tmp/` in TWRP (with `MainOS` unmounted):
```sh
adb push patchers/sensors/qcSensorsDefaults.op3_v3.conf /tmp/qcSensorsDefaults.op3_v3.conf
adb push patchers/sensors/stage_sensors_v3.sh /tmp/stage_sensors_v3.sh
adb shell /sbin/sh /tmp/stage_sensors_v3.sh /tmp/qcSensorsDefaults.op3_v3.conf
```
Rollback (restores Run 111 `qcSensorsDefaults.conf.bak.r111`):
```sh
adb shell /sbin/sh /tmp/stage_sensors_v3.sh --rollback
```

## 6. What to Verify on Live Hardware Boot
1. `Kernel-PnP`: `ACPI\QCOM2495` (`qcSensors8996.dll`) starts `ID=218 Status=0x0` with **NO `ID=830` SurpriseRemoval**, and `WUDFHost.exe` hosting `qcSensors8996.dll` stays resident (`ExitCode` not fired).
2. `SYSTEM.replayed`: `Control\DeviceClasses\{ba1bb692-9b7a-4833-9a1e-525ed134e7e2}` (`GUID_DEVINTERFACE_SENSOR`) publishes OP3 sensor child interfaces (`Accelerometer`, `Gyrometer`, `Compass`, `Proximity`, `AmbientLight`, `Inclinometer`, `Orientation`).
3. `SOFTWARE.replayed`: `Microsoft\Windows NT\CurrentVersion\WUDF\Services\qcSensors\Parameters`:
   - `ConfFile1_Version == 0x00100003`
   - `grp 24..27` populated with OP3 `SSI_DEVINFO` (`02 02 00 00 ...`)
   - `grp 23` starts with `00 02` AND has non-zero UUID slots at `+0x10`, `+0x40`, `+0x70`, `+0xa0` (`LSM6DS3` Accel/Gyro, `MMC34160PJ` Mag, `LTR-559` ALS/Prox) written live by OP3 SLPI!
4. Optional WPP trace GUID (if deeper `qcSensors8996.dll` logs are ever needed): `{86f7944f-a24f-e1a2-a44a-24cda57425ea}` (referenced at `0x10004ddc` / `0x1000a98c`).
