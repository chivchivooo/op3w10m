# OnePlus 3 (MSM8996) W10M — Grand All-In-One Master v2 (`grand_master_v2`)

Reproducible, isolated all-in-one build combining the Run 135 (`#185`) 21-for-21 live-proven 8-layer Grand Master stack **PLUS** `@verifier-2`'s Unicorn-proven Camera AVStream + CPP SMMU fix (`otg_auto_and_imx298/op3_cam_avs0_v2.asli`, `#188`) with **`OP3_CAM_AVS0=1`**.

Zero tracked repo files (`native/bootshim32/*`, `native/op3touch/*`, `tools/*`, `notes/*`) and zero `grand_master_all/` v1 files are modified.

## What's New in Grand Master v2 vs v1

- **`Device (MMU5)` (`ACPI\QCOM2400\5`, `0x00D60000`/`0xC000`, GSIVs `0x127`/`0x128`/`0x12A`, `GUID=bf8f998b-7dd4-4d92-b3af-33f1f8ed3ef1`, `CTXI={0x02,0x05,0x04,0x05,0x04}`)**: Verified 1:1 against OP3 DTB (`arm,smmu-cpp_fd@d60000`) and HP DSDT; already powered by ungated `\_SB.PEP0.SMMC`. Eliminates retail `qccamavs8996.sys` Run 134 `0xC0000005` + `g_VcmMutex` deadlock with **zero edits to retail signed `qccamavs8996.sys`**.
- **`Scope (\_SB.GPU0)` (`_DOD={0x00024321}`, `Device (AVS0)` `_DEP={\_SB.MMU1, \_SB.MMU5, \_SB.VFE0}`, `CHDV` -> `VIDEO\QCOM_AVStream_8996`)**: Exposes BOTH live-proven OP3 cameras (**16 MP Rear Sony `IMX298` `CAMS`** + **8 MP Front Sony `IMX179` `CAMF`**) on Windows `KSCATEGORY_VIDEO_CAMERA`!
- **GPIO 14 (`FPC1020 1V8_EN`) Clobber Fix (`op3_cam_stage1_pep_v2.asli`, `#206`)**: Removes HP Elite x3's `CAM_MCLK1` `TLMMGPIO 0x0E` entries from `\\_SB.CAMP` FSTATE 0/1 (which previously wrote `0x00000001` to `TLMM_GPIO_CFG14` at `t=6 s`), restoring **BOTH** physical Home button (`op3touch` `FpcStage=2, FpcWakeRc=0`) AND full Windows Hello SPI (`op3fpcwbdi` `SelfTestRc=0, WakeRearmRc=0`), while preserving all 6 real OP3 camera pins (`13/15/17/18/19/20`)!
- **All 8 Run 135/137 Live-Proven Layers Preserved Intact**:
  1. Run 129 Core (`HWN1`, `BTH0 Rev=1`, `MBHC`, `SCSS`/`SEN1`, `GPU0` Display Sleep `GPIO 26`+`SMPS5_A`, `CAMP`/`VFE0`/`JPGE`/`FLSH`/`MMU1`/`MMU2`).
  2. Wi-Fi `QCA6174` v2 + 60 B `MCFG (0x0C000000)`.
  3. Cellular Modem PIL `MPSS` + `RFS0` + `IPA`->`BAMF` + `COEX` + `GPS/GNSS` v2.
  4. Simultaneous NFC `PN548/NQ220` v2 + `S1302` Capacitive Keys via `SpbCx` `I2C8` (`0x075B6000` single owner `I2C8`).
  5. Live-Proven Dual-Role USB OTG v2 (`URS0`, 0 `PM02` ints, `_S0W=Zero`, 3-device `PEP0.LPCC`).
  6. Dual Camera (`CAMS` `IMX298` + `CAMF` `IMX179` + `CAMP.INFO=0x01010300` + `CPMX/CPXC` 0 `LDO6_A`) + `MMU5` + `GPU0.AVS0`/`CHDV`.
  7. **Multi-Boot Safe (`OP3_TSENS_THERMAL=0` default, per Run 136/136E `#194`/`#195`)**: All 9 `QCOM24AB..CF` `ThermalZone (TZ*)` ACPI nodes omitted so `qcpep` never crashes on Boot #2+ (hardware TSENS IRQs remain intact inside `PEP0._CRS`).
  8. Windows Hello Fingerprint `FPNT` (`ACPI\OP3F1020`, exclusive TLMM GPIOs `14/86/95`).

## Delivered Boot Images

| Image | Purpose | Guard / Reboot | `OP3_CI_DEV` | `OP3_BUGCHECK_SHOW` | `emu_bcshow.py` |
| --- | --- | --- | --- | --- | --- |
| `trial_grand_master_v2_292s.img` | Run 137 all-in-one live verification (incl. `MMU5` + `QCCamAvs`!) | **292 s** timed PSCI reset + `Q3` | **ON** | **ON** | **PASS** |
| `op3_w10m_grand_master_v2_unguarded.img` | User's unlimited interactive daily-use boot | **NONE** (`OP3_GUARD_NO_TIMEOUT=1` + sticky `r8` quiet latch immune to 15.9 h wrap) | **ON** | **ON** | **PASS** |

## Verification Summary (`verify_grand_master_v2.py` — 76/76 PASS)

- **Shared repo & v1**: 7/7 `native/bootshim32/` base files unchanged, 0 leaks, `grand_master_all/SHA256SUMS.txt` (`6272b65a…`) unchanged.
- **DSDT v2 (`184,383 B`)**: `iasl` **`0 Errors, 10 baseline Warnings`** (0 `Warning 3046`), byte-identical and embedded verbatim (`count=1`) in BOTH images alongside 60 B `MCFG (ECAM=0x0C000000)`.
- **Zero-Collision & Boot-#2/GPIO14 Safety Audit**: 70 devices (`0` dupes), **0 `ThermalZone (TZ*)` nodes & 0 `QCOM24AB..CF` HIDs in DSL & AML**, **0 PEP `TLMMGPIO` clobbers on FPC1020 (`0..3/14/86/95`), Display (`26`), or TouchKey (`76/132`)**, **8 distinct `QCOM2400` MMUs (`MMU0..MMU7`)**, 56 `Memory32Fixed` ranges (`0` cross-device MMIO overlaps), 101 IRQs (`0` unexpected cross-device overlaps), 17 unique TLMM `GIO0` pins (`0` overlaps; `GPIO 26` strictly `GPU0`-only; `GPIO 14/86/95` strictly `FPNT`-only).
- **`acpiexec -di -dt` (`acpiexec_grand_master_v2.log`)**: **93/93 evals, 0 `ACPI Error`, 0 `AE_*`**, all 10 PEP scopes (`STND` count=20), `MMU5` (`0x00D60000/0xC000`, `CTXI=02 05 04 05 04`, `GUID`), `GPU0._DOD=0x24321`, `GPU0.CHDV='QCOM_AVStream_8996'`, `GPU0.AVS0._DEP={MMU1,MMU5,VFE0}`.
- **Guard ELF & Unicorn Proofs**: `292 s` (`mov r0, #292; bl <op3_reset_guard_start>`, blob `2752 B`) & unguarded (`mov r0, #0`, unconditional `b <op3_reset_guard_counter_poll>`, sticky `r8` latch, blob `2816 B`, Unicorn post-15.9h wrap proof **`WRAP_PROOF_OK loops=5 resets=0 mmio_faults=0`**); `tools/emu_bcshow.py` **`PASS`** on BOTH ELFs.
