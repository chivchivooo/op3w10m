# `qcpmic8996.pmi8994_sid2.sys` — PMI8994 `pm_int` SPMI SID 2 Fix (OnePlus 3)

Minimal surgical binary fix for HP Elite x3 retail `qcpmic8996.sys` (`10.0.14393.953`, ARM32 Thumb-2) so `PMI8994` (`pmic_index = 1`, `model = 0x0A`) routes `pm_int` SPMI interrupt operations to **`SID 2/3`** instead of wrongly clobbering `PM8994` (`SID 0/1`).

## 1. Root Cause (Binary-Verified)

Across all **680 `.pdata` functions** in retail uncompressed `qcpmic8996.sys` (`242,792 B`, SHA-256 `d7f50f64fc1d44c2d0b85b053af76868894019873ab424a9d4e17da7f628249c`), there is **exactly one** `PMI8994 (model == 0x0A)` slave-ID defect:

- In `pm_int_init_config` (`PAGE`, `VA 0x00438368`):
  - `PM8994 (model == 0x09)` at `0x004383B6`: `00 27` (`movs r7, #0`) → `base_slave_id = 0` (correct).
  - **`PMI8994 (model == 0x0A)` at `0x00438450` (raw `0x034A50`)**: **`00 27` (`movs r7, #0`)** → stores **`base_slave_id = 0`** at `[0x00432D08 + 1*0x10 + 0x0C]` (**BUG**).
  - `PMI8996 (model == 0x11)` at `0x00438490`: `02 27` (`movs r7, #2`) → `base_slave_id = 2` (correct reference).
- **End-to-end `PM02` (`ACPI\QCOM2458\2`) failure chain**:
  - DSDT `PM02.PMIO` = `{1, 0x02, 0x1040, 0x40, 0x0A, 0xC0, 0x04, 0xA0, ...}` (`pmic_index = 1`, `slave_id = 2`, 10 PMI8994 GPIOs at `0xC000..0xC900`).
  - `qcpmicgpio8996.sys` (`0x401dfc` / `0x4045b8..0x4045d6`) sends `IOCTL 0x80050fb8` (`PM_INT`) to `qcpmic8996.sys` with `pmic_index = 1` and relative peripheral IRQ offsets (`0x0000C000..0x0000C900`, no SID 2 in bits `16..19`).
  - Stock `qcpmic8996.sys` reads `0x00432D08[1].base_slave_id == 0` and emits `SPMI_ADDR = reg_addr | (0 << 16)` via `orr.w r2, r1, r5, lsl #16` (`0x4144a6` / `0x41452a`), misrouting **every `PM02` (`PMI8994`) `GpioInt` configure/enable/mask/clear/status transaction onto `PM8994` (`SID 0`)**!
- **Exact SPMI Bitwise-OR Algebra Proof**:
  - Because `base_slave_id = 2` (`0b10`), `orr.w r2, r1, r5, lsl #16` is simultaneously:
    - **Corrective** for relative SID `0`/`1`: `0x0000xxxx → 0x0002xxxx` (`SID 2`), `0x0001xxxx → 0x0003xxxx` (`SID 3`).
    - **Bit-exact idempotent** for absolute SID `2`/`3` (including the PMI8994 USBIN workaround literal `0x00021300` at `0x004384E0`: `(2 << 16) | 0x00021300 == 0x00021300`).
    - **Zero-impact** on `PM8994` (`pmic = 0`, `model = 0x09`, `base_slave_id` stays `0`) and `PMI8996` (`model = 0x11`, stays `2`).

## 2. Exhaustive Audit of Other `PMI8994` Paths & Related Subsystems

- **`bus_flags` & `0x4161da: cmp r7, #2`**: Ruled out as dead legacy SSBI code — `0x4055dc` (SPMI PnP interface arrival) sets only bit 0 (`bus_flags = 0x01`); `0x40552c` (legacy SSBI GUID `{a535a18f-…}`) sets bit 1 and never fires on MSM8996. Left untouched.
- **LPG (`0x4384e4 → 0x438636`, `0x42fe40`, `0x41e7bc`, `0x41eae8`, `0x41ffac`)**: Already supports `PMI8994 (0x0A)` cleanly with `SID = 3`, 12 channels, periph table `{0xB100, 0xB200, 0xB300, 0xB400, ...}`.
  - **Note on Run 125 `op3batt` v2 `HWN0` `LedRc = 0xC0000001`**: `qcpmic8996.sys` LPG paths already emit `SID 3` (`0x0003B244..0x0003B247`) and have zero `PMI8994` slave-ID bugs. `0xC0000001` originates from either `qcpmic8996!0x40ac1c`/`0x40ad34` (mapping any non-zero `pm_err_flag_type` from SPMI access on `0x3B100..0x3B300` to `STATUS_UNSUCCESSFUL`) or `mshwnclx!0x10004c92` (request/device-count check); `qcpmic8996.pmi8994_sid2.sys` intentionally leaves `pm_lpg_*` unmodified.
- **FLASH (`0x4381d0`)**: Supports `0x0A` and `0x11` identically (`SID = 3`, `0xD300`); `FLSH` (`DEVINTERFACE_LAMP`) already passed `ID=218 0x0` in Run 127.
- **GPIO (`0x438240`), MPP (`0x4387c4`), WLED (`0x438f00`), SMBCHG (`0x438a8c`), VREG (`0x4388f0`), NPA (`0x438c24`)**: All explicitly handle `model == 0x0A`.

## 3. Exact Binary Patch (2 Bytes Total)

| Raw Offset | VA (`ImageBase 0x400000`) | Stock | Patched | Meaning |
|---:|---:|---:|---:|---|
| `0x00150` | PE `OptionalHeader.CheckSum` | `0x13` | `0x15` | CheckSum `0x0003c513 → 0x0003c515` |
| `0x34A50` | `0x00438450` (`PAGE`) | `0x00` | `0x02` | `00 27` (`movs r7, #0`) → `02 27` (`movs r7, #2`) |

- Exact file size preserved: **`242,792 B` (`0x3B468`)**.
- PE Security Directory certificate table preserved byte-for-byte: `(off=0x38C00, size=0x2868)`.
- Base relocations: `4,823` total (`809` `HIGHLOW` + `4,014` `ARM_MOV32T`), **`0` conflicts** at `0x00438450` (nearest: `0x0043840E` and `0x00438458`).

## 4. Verification Results (`verify_qcpmic_sid2.py`)

Executed full PE audit + **relocated Unicorn ARM32 Thumb-2 emulation at `RELOC_BASE = 0x8FBC0000`** (all `4,823` base relocations applied):

- **`pm_int_init_config` (`0x438368`)**:
  - `PM8994 (pmic=0, model=9)`: `base_slave_id` STOCK `0` → PATCHED `0` (untouched).
  - `PMI8994 (pmic=1, model=10)`: `base_slave_id` **STOCK `0` (BUG) → PATCHED `2` (FIXED)**; WDF timer/lock + USBIN `0x00021300` init intact.
  - `PMI8996 (pmic=1, model=17)`: `base_slave_id` STOCK `2` → PATCHED `2` (untouched).
- **`pm_int` SPMI dispatch (`0x41c804` / `0x41c850` / `0x41c304` → `0x416160`/`0x4160a4` → `0x414478`/`0x414504`)**:
  - `PM02` GPIO1 rel SID 0 (`0x0000C000`): STOCK `0x00c016` → **PATCHED `0x02c016`**.
  - `PMI8994` rel SID 1 (`0x0001C000`): STOCK `0x01c016` → **PATCHED `0x03c016`**.
  - `PMI8994` abs USBIN (`0x00021300`): STOCK `0x021316` == **PATCHED `0x021316`** (idempotent).
  - `PM8994` pri GPIO1 (`0x0000C000`): STOCK `0x00c016` == **PATCHED `0x00c016`** (zero regression).
  - `PM02` `pm_int_enable` RMW: STOCK `0xc016..0xc011` → **PATCHED `0x2c016..0x2c011`**.
  - `PM02` `pm_int_set_trigger`: STOCK `0xc016..0xc015` → **PATCHED `0x2c016..0x2c015`**.
- **Regressions**: `pm_lpg_init_config` + `pm_lpg_pwm_value(ch=1)` writes `0x3b245/44/47/45/44`, `pm_flash_init_config`, `pm_gpio_init_config` all `rc=0` and byte-identical stock vs patched.

## 5. TWRP Staging & Rollback (`stage_qcpmic_sid2.sh`)

LF-only POSIX `sh` stager (`sh -n` + `MOCK_NO_MOUNT=1` install, idempotent re-run, `--rollback`, and missing-backup guard all verified). Targets uppercase `Windows/System32/Drivers/qcpmic8996.sys`, WOF-safe (`.tmp_sid2` + `sync` + SHA-256 verify + `mv`), preserves `.bak_stock`, and performs RO remount SHA-256 verification:

```sh
# Push to TWRP /tmp:
adb -s <OP3_SERIAL> push qcpmic8996.pmi8994_sid2.sys /tmp/qcpmic8996.pmi8994_sid2.sys
adb -s <OP3_SERIAL> push stage_qcpmic_sid2.sh /tmp/stage_qcpmic_sid2.sh

# Install (expects QCPMIC_SID2_RO_VERIFIED_PASS + BOTH_UNMOUNTED_CLEAN):
adb -s <OP3_SERIAL> shell sh /tmp/stage_qcpmic_sid2.sh

# Rollback (expects QCPMIC_SID2_ROLLBACK_RO_VERIFIED_PASS + BOTH_UNMOUNTED_CLEAN):
adb -s <OP3_SERIAL> shell sh /tmp/stage_qcpmic_sid2.sh --rollback
```

## 6. Deliverables

- `qcpmic8996.pmi8994_sid2.sys` (`242,792 B`, SHA-256 `bd54f0b24aaa60086337a3a6c6759bb99d126ae62ba5216add6e55eaa51f0a65`)
- `patch_qcpmic_sid2.py` — reproducible builder with strict stock/reloc/checksum/diff assertions
- `verify_qcpmic_sid2.py` — PE + relocation + relocated Unicorn ARM32 Thumb-2 verifier
- `stage_qcpmic_sid2.sh` — LF-only POSIX WOF-safe TWRP stager (`--rollback` + RO verify)
- `README.md`, `SHA256SUMS.txt`
