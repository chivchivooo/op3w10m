# Technical Architecture & Platform Invariants (`op3w10m`)

This document summarizes the boot chain, ACPI/PEP engineering, clean-room drivers, binary patches, and critical platform invariants behind the OnePlus 3 (`MSM8996`) Windows 10 Mobile (`10.0.14393.953`) port.

---

## 1. AArch32 Boot Chain (`boot/bootshim32` + `boot/grand_master_v2`)

The OnePlus 3 ships with a 64-bit Android Little Kernel (`aboot`), while Windows 10 Mobile (`10.0.14393.953`) is 32-bit ARMv7 (`ARMNT`, Thumb-2). Our boot image (`op3_w10m_grand_master_v2_unguarded.img`, `10,043,392 B`, SHA-256 `0e33c3ba…`) bridges the two:

1. **AArch32 Relocation & UEFI SEC/DXE Shim (`bootshim_con32_reloc.S`, `sec_ae0.S`, `sec_dxecore.S`):**
   - Boots as an Android `boot.img` kernel with appended stock OnePlus 3 DTB, relocates itself cleanly, installs ARMv7 vectors (`boot/vec32/vec32.S`), and launches the 32-bit UEFI SEC/DXE payload with true Write-Back caching (`SCTLR.TRE=0`), `ArmCpuDxe` (`XP=0`), `UFSDxe`, `TzDxe`, in-RAM `VariableDxe` (`emu_var.c`), `op3_gop.c`, and `op3_touch_probe.c` hardware rail pre-init.
   - Enables `OP3_CI_DEV=1` (`op3_ci_dev.c`) for loading our unsigned/test-signed clean-room ARM32 drivers and `OP3_BUGCHECK_SHOW=1` (`op3_bugcheck_show.c` + `op3_bugcheck_stub.S`, Unicorn-verified via `tools/emu_bcshow.py`) for live framebuffer crash diagnostics.
2. **CPU3 Secondary Core Guard (`op3_reset_guard.S` + `op3_unguarded_notimeout.patch`):**
   - Reserves CPU3 (`MPIDR 0x101`) outside Windows (`OP3_PEP_3CPU=1`) to run panel scanout handoff during early boot (`OP3_GUARD_QUIET_AFTER=3`, releasing MDSS before `qcdxkm8996.sys` starts at `t ≈ 7 s`) and monitor the `KeBugCheck2` `'BGCK'` RAM mailbox.
   - In the daily unguarded build (`OP3_GUARD_NO_TIMEOUT=1`), the timed PSCI `SYSTEM_RESET` branch is replaced with an unconditional poll loop and a sticky `r8` quiet latch immune to the 32-bit `CNTPCT` 15.9-hour counter wrap (Unicorn-proven: `WRAP_PROOF_OK loops=5 resets=0 mmio_faults=0`).
3. **ACPI Table Replacement (`op3_acpi_audit.c`, `op3_acpi_tables.S`, `dsdt_grand_master_v2.dsl`):**
   - Replaces the HP Elite x3 ACPI tables at DXE time with OnePlus 3-specific MADT (GICv3 + MSI frame), GTDT (Arch Timer only), 60 B `MCFG` (`ECAM=0x0C000000` for QCA6174 PCIe Wi-Fi), and our compiled `dsdt_grand_master_v2.aml` (`184,383 B`, SHA-256 `da3029a6…`, **70 devices, 8 distinct `QCOM2400` MMUs `MMU0..MMU7`, 56 non-overlapping MMIO ranges, 17 exclusive TLMM pins, `acpiexec` 93/93 evals with 0 errors**).

---

## 2. Critical Platform Invariants (DO NOT BREAK)

### 2.0 Boot image v3, `qcpep` and standby belong together
- `boot/grand_master_v3`, `patchers/qcpep_op3`, `stage_standby_hive.py` and `op3touch.sys` were made and tested as one set. Sections 1 and 2.3 describe v2. In v3 there is no reset guard on CPU3, so Windows uses all four cores.
- `DisableCCI` must stay `5`. Any other value that allows M4M M3 resets the phone in standby.
- `DisableVddMin` must stay `1`. With `0` the phone hangs in standby and only a forced reset helps.
- Service `qcpep` must have `Start = 3`. With `0` the Windows loader checks the signature and stops with `0xC0000428`.

### 2.1 `QcTree8996` CPU0 SMC Affinity (`patchers/qctree_cpu0_fix/patch_qctree_cpu0.py`)
- **Symptom solved:** Intermittent BugCheck `0x101` (`CLOCK_WATCHDOG_TIMEOUT`) caused by TrustZone `SMC` calls issued from non-CPU0 Kryo cores under OP3's QSEE firmware.
- **Fix:** Injects position-independent Thumb-2 wrappers (`smc0_cpu0` @ `0x401050`, `smc1_cpu0` @ `0x4010B0`) into zeroed `TREE_SMC` section slack, wrapping all 3 `BL` call sites (`0x40A600`, `0x40A96E`, `0x40ABA6`) with `KeGetCurrentIrql() < DISPATCH_LEVEL` → `KeSetSystemAffinityThreadEx(1)` → `orig_smc` → `KeRevertToUserAffinityThreadEx(prev)`. Also redirects `TZAPPS` GPT TypeGUID (`0x0E37C`) to Microsoft Basic Data so `EFIESP:\tzapps\fpctzapp.mbn` resolves.
- **Result:** `27-for-27` consecutive live boots free of BugCheck `0x101`.

### 2.2 `qcpmic8996` `PMI8994` SPMI Slave ID 2 (`patchers/qcpmic_sid2_fix/patch_qcpmic_sid2.py`)
- **Symptom solved:** Retail HP Elite x3 `qcpmic8996.sys` (`pm_int_init_config` @ `0x00438450`) had `movs r7, #0` for `PMI8994` (model `0x0A`), misrouting all `PM02` (`QCOM2458\2`) relative-SID 0/1 interrupt accesses onto `PM8994` SID 0/1 instead of `PMI8994` SID 2/3.
- **Fix:** Single 2-byte surgical patch (`00 27` → `02 27`, `movs r7, #2`) with recomputed PE CheckSum, preserving exact `242,792 B` file size and leaving `PM8994` (`0x004383B6`) untouched.

### 2.3 `OP3_TSENS_THERMAL=0` Multi-Boot Invariant
- **Symptom solved:** Exposing the 9 HP `QCOM24AB..CF` `ThermalZone (TZ*)` ACPI nodes caused Windows to persist `Service=qcpep` bindings across Boot #1, triggering an early Boot #2 bugcheck on multi-boot.
- **Fix:** Default `OP3_TSENS_THERMAL=0` omits all 9 `ThermalZone` nodes while keeping hardware TSENS interrupts intact inside `PEP0._CRS`. Verified across 5 consecutive multi-boots (`Runs 137–141`, `TSENS = []`, `0` crashes).

### 2.4 `MainOS\DPP` (`Inode 40`) & `PLAT` (`sda17`) Modem EFS Isolation
- `MainOS\DPP` is a mandatory NTFS volume reparse point (`0xA0000003`) resolving to `sda17` (`PLAT`). Replacing it with a plain directory causes `AccountProvSvc.dll` → `SecMgr.sys` `IOCTL 0x0022E028` NULL-DACL lockdown on `C:`, breaking AppContainer apps.
- Setting `QCREMOTEFS\FileBased = 1` in **both** `Services` and `DriverDatabase` keeps `bootmodem_fs{1,2,g,c}` strictly isolated on `sda17` (`PLAT`), guaranteeing **zero writes** to physical UFS modem partitions (`sdf1`/`sdf2`/`sde7`/`sdf3`/`sda2`).

### 2.5 Dual Camera `MMU5` (`0x00D60000`) + `GPU0.AVS0`/`CHDV` (`op3_cam_avs0_v2.asli`)
- Retail `qccamavs8996.sys` faulted (`0xC0000005` + `g_VcmMutex` deadlock) without the CPP/FD SMMU node.
- Adding `Device (MMU5)` (`ACPI\QCOM2400\5`, `0x00D60000`/`0xC000`, GSIVs `0x127`/`0x128`/`0x12A`, `CTXI={0x02,0x05,0x04,0x05,0x04}`) and `Scope (\_SB.GPU0)` (`_DOD={0x00024321}`, `Device (AVS0)` `_DEP={MMU1,MMU5,VFE0}`, `CHDV='QCOM_AVStream_8996'`) unlocks `KSCATEGORY_VIDEO_CAMERA` for both Rear Sony `IMX298` (`CAMS`) and Front Sony `IMX179` (`CAMF`) with **zero modifications** to retail signed `qccamavs8996.sys`.

### 2.6 Exclusive `GPIO 14` (`FPC1020 1V8_EN`) Ownership (`op3_cam_stage1_pep_v2.asli`)
- HP Elite x3's `\_SB.CAMP` PEP `FSTATE 0/1` originally toggled `TLMMGPIO 0x0E` (`GPIO 14` = HP `CAM_MCLK1`), overwriting OnePlus 3's `FPC1020 1V8_EN` power enable at `t = 6 s`.
- Removing `TLMMGPIO 0x0E` from `op3_cam_stage1_pep_v2.asli` (while preserving all 6 real OP3 camera pins `13/15/17/18/19/20`) restored both `op3touch` Home (`FpcStage=2, FpcWakeRc=0`) and `op3fpcwbdi` Windows Hello SPI (`SelfTestRc=0, WakeRearmRc=0`, live ETW `ID=1300`).

### 2.7 Simultaneous `S1302` Capacitive Keys + `PN548` NFC on `SpbCx I2C8`
- On OnePlus 3, both the `S1302` capacitive touch keys (`0x20`) and the `NXP PN548/NQ220` NFC controller (`0x28`) share `BLSP2 QUP2` (`0x075B6000`, `\_SB.I2C8` @ 400 kHz).
- `op3_nfc_touchkey_coexist.patch` makes `I2C8` the sole `0x075B6000` MMIO owner, declaring `I2cSerialBusV2` connections for both `TCHP` and `NFCD`. `op3touch.sys` (`op3_spb_s1302.inc.c`) speaks to `S1302` via `SpbCx` (`\Device\RESOURCE_HUB\%08x%08x`, `IOCTL_SPB_EXECUTE_SEQUENCE 0x00041808`) on its `PASSIVE_LEVEL` worker thread with zero raw MMIO on `0x075B6000` and zero touch-loop jitter.

### 2.8 Battery & Charging Safety (`drivers/op3batt/`)
- `op3batt.sys` v3 implements a clean-room WDM Battery Miniclass (`battc.sys`) reading OnePlus 3's TI `BQ27541` fuel gauge + read-only `PMI8994` observer and driving the top-left two-tier GREEN/RED RGB LED.
- **Dash Charge (5V/4A) is intentionally kept OFF** for hardware thermal and battery safety.

### 2.9 Offline NTFS Editing Invariants (Hives, WOF, SRD, ACDB, PIN ACL)
- **After Windows has run**, TWRP does not mount `MainOS` for writing, and `fsck.ntfs -d` / `ntfsfix -d`, which would allow it, damage access rules. Use [`install/phone.py`](../install/phone.py): it writes a file over itself, to the same clusters. The rules below are for a file system that TWRP does mount for writing.
- **Strict in-place registry hive overwrite (`sda16` `MainOS`):** Never `mv`, `rm`, or unlink `Windows/System32/config/SYSTEM` or `SOFTWARE`. Pull `SYSTEM`, `SYSTEM.LOG1`, `SYSTEM.LOG2` (and `SOFTWARE*`), replay dirty logs with `tools/hive_replay.py`, apply zero-growth edits (`new_size == orig_size`), and write strictly in-place (`cat /tmp/SYSTEM.new > /mnt/m/Windows/System32/config/SYSTEM`, `: > .../SYSTEM.LOG1`, `: > .../SYSTEM.LOG2`, `sync`) to preserve NTFS MFT inodes and `SYSTEM+Administrators` Security Descriptors. Always verify via a fresh read-only unmount + remount (`umount` then `mount.ntfs -o ro`, never `-o remount`).
- **`StateRepository-Machine.srd` (`sda19` `Data`) & post-debloat rollback:** Preserve `journal_mode=wal` and the original NTFS inode via strict in-place `cat new > StateRepository-Machine.srd`, `: > StateRepository-Machine.srd-wal`, and `rm -f StateRepository-Machine.srd-shm`. Never restore a pre-debloat `SOFTWARE` hive or `StateRepository-Machine.srd` after running live `PackageManager` HP app removal; always delta-patch the freshest post-debloat hives.
- **WOF reparse symlinks (`0x80000017`) & ACDB placement (`sda16`):** Retail FFU files on `MainOS` are often WOF-compressed reparse files (`0x80000017`) that appear as dangling symlinks to TWRP `ntfs-3g`. Never `cp` over or `sha256sum` a WOF symlink directly: test `[ -e "$f" ] || [ -L "$f" ]`, move the stock WOF file aside with `mv "$f" "$f.bak_stock"`, copy your replacement to `"$f.tmp"`, verify its SHA-256, `mv -f "$f.tmp" "$f"`, `sync`, and re-verify on a fresh read-only mount. Audio calibration files (`Codec_cal_8996.acdb`, `Handset_cal_8996.acdb`, `Speaker_cal_8996.acdb`, `Headset_cal_8996.acdb`) belong in `Windows\System32\` (not `Windows\System32\Drivers\`).
- **PIN / Windows Hello `SystemCertificates/My` ACL (`sda19` `Data`):** If `Users/DefApps/APPDATA/ROAMING/MICROSOFT/SystemCertificates/My` carries a broken NTFS ACL after initial provisioning, Sign-in Options PIN setup fails. Moving that empty directory aside from TWRP lets Windows recreate it with clean inheritable ACLs on next boot.

---

## 3. Clean-Room Drivers Summary

| Driver | Source Directory | Size | Verified Release SHA-256 | Role |
| --- | --- | ---: | --- | --- |
| `op3touch.sys` | `drivers/op3touch/` | 40,960 B | `882f5ce004ed54b6e9f193bc9db0fb36f43ee78192c9ca194fa14fae70a38d5f` | 10-slot `S3718AR` touch (`4319×7679`, `Prediction=1`), `S1302` SpbCx Back/Search, `PMI8994 MPP4` key backlight, `FPC1020` Home, Alert Slider (ringer profile), key vibration, dynamic `USBIN` VBUS, UFS link sleep |
| `op3batt.sys` | `drivers/op3batt/` | 28,672 B | `33f7a5cce73b8d0afa0263fd69090c47fe55fa8beb5d53bcc705f87ca68ac07d` | TI `BQ27541` fuel gauge, `PMI8994` RO Observer, top-left RGB charging LED (Dash Charge OFF). |
| `op3fpcwbdi.sys` | `drivers/op3fpcwbdi/` | 45,056 B | `befa61bab3cf2d1e8b8b94e7ecbda703eed793792ccbfa108fc55b2d37723f9e` | WBDI biometric driver (`SPDRP_EXCLUSIVE`, `ACPI\OP3F1020\0`) bridging retail WHQL `FpcSensorAdapter`/`FpcEngineAdapter` to OP3-signed `fpctzapp.mbn`. |
| `op3haptics.sys` | `drivers/op3haptics/` | 7,680 B | `f51b5abe1c05a6439ad5a7a2ffb6ec57d8ca1feeb797399b34d6ffda95312773` | Vibration motor (PMI8996 haptics, ERM), experimental |
| `op3usbc.sys` | `drivers/op3usbc/` | 28,672 B | `37d7a2b8fc414e5329b22b16e1dff20b0631bb8dfd10e3cde3389be42f89b842` | USB accessories (`FUSB301`, host role, 5 V), experimental |

---

## 4. Reference Patched Artifact Checksums

These SHA-256 digests identify the exact verified outputs produced by the scripts in `patchers/` and `boot/grand_master_v2/` when run against retail HP Elite x3 (`10.0.14393.953`) and stock OnePlus 3 inputs:

| Artifact | Producer | Size (B) | SHA-256 |
| --- | --- | ---: | --- |
| `op3_w10m_grand_master_v2_unguarded.img` | `boot/grand_master_v2/build_grand_master_v2.sh` | 10,043,392 | `0e33c3bacafae6b7f33b97f69bcf00a2c1f119bb8a499057e9b809af2bfd40d0` |
| `trial_grand_master_v2_292s.img` | `boot/grand_master_v2/build_grand_master_v2.sh` | 10,043,392 | `b13f7ae193316512a46dc5907da37981cfa445325995fc44ed297e103ee850f3` |
| `dsdt_grand_master_v2.aml` | `boot/grand_master_v2/build_grand_master_v2.sh` | 184,383 | `da3029a6f3d2c89efd254a6ad06fe22337b45b2abf467055debeb4dd10e13c40` |
| `op3_w10m_grand_master_v3.img` | `boot/grand_master_v3/build_grand_master_v3.sh` | 10,027,008 | `4d142f92ee46a6731923a569169a6b7c474895539385b086ea6c7b7c6786b489` |
| `dsdt_grand_master_v3.aml` | `boot/grand_master_v3/build_grand_master_v3.sh` | 184,533 | `b38ec97c6185c81370241d0d6f5390630b1cf327fb7e349b5d91421453cd4822` |
| `qcpep8996.sys` | `patchers/qcpep_op3/patch_qcpep.py` | 1,429,608 | `d1d3a4dfb02e20fb86fe1182479f901faf5caec2d561f31cd388cc1cff2b2034` |
| `qcpmic8996.sys` (flash LED) | `patchers/pmi8996_flash/patch_qcpmic_flash.py` | 242,792 | `d818817a5b3bfcd704e213e61ad2e345952131dd52f69a0ed6ecd7a970dee05c` |
| `qccamflash8996.sys` | `patchers/pmi8996_flash/patch_qccamflash.py` | 55,296 | `2023fe60878711d77a341e36fdc303c9a7393298454311287a3d2effd331322c` |
| `qcdxkm8996.sys` | `patchers/gpu_venus_sleep/patch_qcdxkm.py` | 1,990,656 | `52f35dd23b8d3fece4673c65e66ee6f379340906022af67aba161976bb824d65` |
| `ufxsynopsys.sys` | `patchers/usb_vbus/patch_ufxsynopsys.py` | 110,592 | `a1489b5ba5e81c705161cd2d3982aeb77e1dfc70b5aa6ac78c709651ad04f5df` |
| `qcipcrouter8996.sys` | `patchers/proximity/patch_qcipcrouter.py` | 46,080 | `9691accaa6b39bc6b7215a8f70b671dba0dc5f1347de0178dcf8a599df259b4f` |
| Rear camera, step 2 | `patchers/camera/patch_imx298_color_af.py` | 1,721,344 | `cc989b22fed47eb249dcd35404d99a280d820b802fedace1a2dcbeb09223cca2` |
| Front camera, step 2 | `patchers/camera/patch_imx179_id_mask.py` | 1,389,568 | `817c8b212f4853c13abcdc70726d0d3227f31c2040ec06729dc8de6a634c712f` |
| Front camera, step 3 | `patchers/camera/patch_imx179_phy_select.py` | 1,389,568 | `bdbe1c6b17901a584b9f5d58ee9b18c8db8342155cdd7a5a05879b4463899045` |
| `qccamplatform8996.sys` | `patchers/camera/patch_cci_clock_stretch.py` | 86,528 | `51a3f9282016e2be663e4aacc141d7fabe5a6bda01efd0c78f69ff76b5434742` |
| `QcTree8996.bypass4_cpu0.sys` | `patchers/qctree_cpu0_fix/patch_qctree_cpu0.py` | 81,512 | `05dc87e78f7ad71ce48a41e092bb4ebe41dc44e3c39980ee849925e6a05ed839` |
| `qcpmic8996.pmi8994_sid2.sys` | `patchers/qcpmic_sid2_fix/patch_qcpmic_sid2.py` | 242,792 | `bd54f0b24aaa60086337a3a6c6759bb99d126ae62ba5216add6e55eaa51f0a65` |
| `qccamrearsensor_imx298_op3.sys` | `patchers/camera/patch_ov16860_to_imx298.py` | 1,721,344 | `fb5ba876b34ec2254104453ac2355d830d955b85f84954e6ebf0577987f90e54` |
| `qccamfrontsensor_imx179_op3_stream.sys` | `patchers/camera/patch_imx268_to_imx179_v2.py` | 1,389,568 | `90e9a3f6a477f97b60641ee93d8cc38b02ec0db7d20f7753b8065e077ccd7f4d` |
| `qcSensorsDefaults.op3_v3.conf` | `patchers/sensors/qcSensorsDefaults.op3_v3.conf` | 20,065 | `67dbf8cc458554bfaa3aed8923fc01e292032be6b3fe51edd48a144988c9867f` |
| `Codec_cal_8996.acdb` | `patchers/audio_acdb/build_mic_artifacts.py` | 13,297 | `91a2661c2631ba8bce3d4baa30b01b53b786f0d449feb3d5740067d01ed61c6b` |
| `Handset_cal_8996.acdb` | `patchers/audio_acdb/build_voice_acdb_stage2.py` | 487,240 | `729c4ebd5d538c41ea2df0a301b41cac357de62b71ba0d470ad2383ca1a20d7a` |
| `Speaker_cal_8996.acdb` | `patchers/audio_acdb/build_voice_acdb_stage2.py` | 620,523 | `d8493f2dedcabf216c7b31afbd61ff81005adf0480b0a132c4651be4ba8f637c` |
| `Headset_cal_8996.acdb` | `patchers/audio_acdb/build_voice_acdb_stage2.py` | 251,005 | `8fd92f5adfa235c24ccd265a909eff5b93c34d11130d13bae8bddbf0236b8c8e` |
