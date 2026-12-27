# `op3fpcwbdi.sys` — Stage-2 Native ARM32 Windows 10 Mobile Windows Hello WBDI + HP `0x00442014` <-> OP3 QSEE `fpctzapp.mbn` Driver

Native ARM32 WDM biometric driver for **OnePlus 3 (`MSM8996` / `FPC1020-1245` / stock OP3 QSEE `fpctzapp.mbn`)** on Windows 10 Mobile `10.0.14393.953` (HP Elite x3 FFU).

Enables **real Windows Hello fingerprint enrollment, persistence, and unlock** using **100% unmodified WHQL-signed Microsoft & HP user-mode adapters** (`wbiosrvc.dll`, `FpcSensorAdapter.dll`, `FpcEngineAdapter.dll`, `WinBioStorageAdapter.DLL`) — **zero UMCI signing bypasses required**.

---

## 1. Stage-2 Architecture & Machine-Code Verified Proofs

### 1.1 Zero-Key Gatekeeper HAT Proof (`op3_fpctzapp.mbn` + OP3 `backup/tz.img`)
- Disassembly of OP3's fused **`op3_fpctzapp.mbn`** (`ad17553f…`) proved that `fpc_ta_end_enrol` (`0x46ea`) gates template commit on `ldrb r12, [r4, #0x10c0]` (`auth_challenge_validated`): if `0`, it silently skips `fpc_db_add_fingerprint` and discards the template!
- `cmd 0x27` (`GET_HW_AUTH_CHALLENGE`, `0x3782 -> 0x5dd0`) writes an 8-byte random challenge into **`req[2..3]`** (`strd r0, r1, [r6, #8]`), which **`QcTree8996.bypass4_cpu0.sys!TzAppSend` (`0x40bc76..0x40bc8e`)** copies back to the caller.
- `cmd 0x26` (`VALIDATE_AUTH_CHALLENGE`, `0x374a -> 0x5be8`) validates a 69-byte (`0x45 B`) Android `hw_auth_token_t` passed via QSEE shared buffer (`req[1]=phys_addr, req[2]=0x45`) using `qsee_hmac(SHA256=2, token[0..0x24], 0x25, key=ctx+0x08, key_len=*(uint16_t*)(ctx+0x28))`. Before `SET_ENCAPSULATED_KEY`, `key_len == 0`.
- Disassembly of OP3's fused **`<backup>/tz.img`** (`CHmac_invoke @ 0xb026158`, `0xb0ae1e0..0xb0ae308`) proved that QSEE's `CHmac` only requires `key_ptr != NULL` (`ctx+0x08` is non-NULL), copies `0` bytes when `key_len == 0 < 0x41`, **zero-pads all 64 bytes of `key_block` (`0x00 * 64`), and returns `0` (`SUCCESS`)**!
- Therefore `op3fpcwbdi.sys` computes freestanding `HMAC-SHA256(key="", token[0..0x24])` and passes it to `cmd 0x26` via a 4 KiB-aligned `MmAllocateContiguousMemorySpecifyCache(..., MmNonCached)` DMA buffer (`< 4 GiB`). `cmd 0x26` returns `0`, sets `ctx+0x10c0 = 1`, and `cmd 0x05 END_ENROL` commits real FPC1020 templates to `ctx->db` (slots `0..4`, mapped to monotonic non-zero HP `tid >= 1`).

### 1.2 Cancellable Async `IOCTL_BIOMETRIC_CAPTURE_DATA (0x00440014)`
- Disassembly of retail **`FpcSensorAdapter.dll!StartCapture` (`0x1000251e..0x10002694`)** proved:
  1. First sends `0x00440014` with `out_len = 4` (size probe -> `op3fpcwbdi.sys` returns `STATUS_SUCCESS, Info=4, *(ULONG*)buf = 0x24`).
  2. Next allocates `0x1000 B` and sends overlapped `0x00440014` — and **requires `STATUS_PENDING` (`ERROR_IO_PENDING = 0x3e5`)** (`0x10002658: cbnz r0, 0x10002694` skips storing `*out_overlapped` on synchronous completion!).
- `op3fpcwbdi.sys` enqueues the capture IRP under `IoAcquireCancelSpinLock` with `SL_PENDING_RETURNED` and a race-free `op3f_cancel_capture_irp` routine (0 `LDREX/STREX`), returning `STATUS_PENDING`.
- Dedicated `op3f_capture_thread` polls OP3 `cmd 0x0A` (`fpc_lib_capture_image`, `0x8514` state machine `4 -> 2 -> 0`) every `30 ms` under `ta_mutex` until `rc == 0` (`FPC_CAPTURE_OK`), completing with `OP3F_WINBIO_CAPTURE_DATA {PayloadSize=0x24, WinBioHresult=S_OK, SensorStatus=1 (ACCEPT), RejectDetail=0}` — matching `FpcSensorAdapter!FinishCapture` (`0x10002776..0x100027c0`) with zero raw pixel transfer.

### 1.3 Complete HP `IOCTL 0x00442014` <-> OP3 `fpctzapp.mbn` Protocol Table

| HP `(target, cmd)` | Retail HP Caller (`FpcEngineAdapter.dll`) | OP3 QSEE Translation (`op3_fpctzapp.mbn`) |
|---|---|---|
| `(9, 0x02)` | `EngineAdapterAttach` | `cmd 0x00` (`INIT_SENSOR_CFG`) + `cmd 0x1E(0)` (`SET_ACTIVE_FP_SET`) + `cmd 0x15` (`GET_INDICES`) + `cmd 0x0C` wake re-arm |
| `(9, 0x01)` | `EngineAdapterDetach` | Closes any dangling enroll (`0x05`) + `cmd 0x0C` (`FPC_WAKE_SETUP`) wake re-arm |
| `(9, 0x03)` | Telemetry ETW stats (`0x42 B`) | Returns `status=0` with `-1` (`0xFFFF`) terminators at `+0x12` & `+0x26` |
| `(1, 0x00)` | `CreateEnrollment` | `cmd 0x1E(0)` + **`cmd 0x27` -> zero-key HAT -> `cmd 0x26`** + `cmd 0x03` (`BEGIN_ENROL`) |
| `(1, 0x01)` | `UpdateEnrollment` | `cmd 0x04` (`ENROL`) + `cmd 0x30` (`GET_REMAINING_TOUCHES`); maps progress `100`->`0`, bad img `4`->`4`, same area `5`->`5`, progress->`1` |
| `(1, 0x02)` | `EndEnrollment` | `cmd 0x05` (`END_ENROL`) -> slot `0..4` -> monotonic non-zero `tid` at `resp[+8]`, `status=0` at `resp[+0x0C]` + DB cache refresh + `0x0C` wake re-arm |
| `(1, 0x03)` | `Identify` | `cmd 0x15` (`GET_INDICES`) filtered by `AllowedSlotMask` -> `cmd 0x07` (`BEGIN_IDENTIFY`) -> `cmd 0x08` (`IDENTIFY`) -> `cmd 0x09` (`END_IDENTIFY`) -> `tid` at `resp[+0x0C]` + `0x0C` wake re-arm |
| `(1, 0x04)` | `CheckTemplateUpdated` | Returns `1` once when `cmd 0x08` returned `id_res == 2` (self-learning template update), then `0` |
| `(1, 0x0A)` | `ClearTemplates` | Enables `HasAllowedFilter=1, AllowedSlotMask=0` so deleted WinBioStorageAdapter records never match |
| `(4, 0x09)` | `SaveSecureDb` size query | `cmd 0x13` + `cmd 0x14` (DMA shbuf) -> wraps raw OP3 DB with `OP3F_DB_META_HEADER` (`"DOP3"`, `0x30 B`) -> size in `resp[+0x0C]` |
| `(4, 0x0C)` | `SaveSecureDb` chunk read | Streams `<= 0xFFF8 B` chunks at `out+0x10` |
| `(4, 0x0B)` | `LoadSecureDb` chunk write | Accumulates `<= 0xFFF8 B` chunks -> `cmd 0x12` (`SET_TEMPLATE_DB` via DMA shbuf) + `cmd 0x1E(0)` + restores `SlotTid[0..4]` |
| `(10, 0x02)` | `CommitEnrollment` SID bind | Acknowledges (`resp[+8]=0`) |
| `(10, 0x04)` | `ExportTemplate` | Refreshes wrapped DB (`ExportedTid=tid`) -> returns total size (`req_chunk==0`), then streams `<= 0xFFF8 B` chunks at `out+0x2C` |
| `(10, 0x03)` | `LoadTemplate` | Accumulates chunks; only overwrites TZ DB if newer generation or TZ DB empty; adds `ExportedTid` slot to `AllowedSlotMask` |
| `(10, 0x00)` | `EngineAdapterCreateKey` | Keeps the key in NonPagedPool and in the registry (see below), returns `SHA-256(key)` as 32 B `KeyId` (supports size query `out_cap < 32` -> `resp[+8]=1, resp[+0x10]=32`) |
| `(10, 0x01)` | `IdentifyFeatureSetSecure` | Computes `wbiosrvc!0x10068390` `PCP_HMAC_AUTH_SIGNATURE` (`HMAC-SHA256(Key, SHA256(nonce \|\| be32(-30) \|\| SHA256(SID)))`), or `-10` (`WINBIO_E_KEY_NOT_FOUND`) |
| `(6, *)` | Debug image dump | Cleanly returns `-1` (disabled like release TA) |

> **Security / Architecture Note on `(10, 0x00)` / `(10, 0x01)`**: All fingerprint image capture, enrollment, template storage, and biometric matching run **100% inside hardware QSEE TrustZone (`op3_fpctzapp.mbn`)**. Because OnePlus 3 has no hardware TPM 2.0 and its fused stock Android-signed `op3_fpctzapp.mbn` does not include HP's WinBio NGC key vault, `(10, 0x00)`/`(10, 0x01)` Windows Hello NGC HMAC keys are kept in kernel `NonPagedPool` (`OP3F_STAGE2_STATE.HelloKeys`, zeroed on unload/remove). Windows expects the sensor to remember the key over a restart, so the newest one is also stored in `Parameters\HelloKey`, a registry key only SYSTEM can open. `wbiosrvc` itself keeps the same key in `SOFTWARE`, protected with secrets from the same phone. This lets the unmodified `wbiosrvc.dll` + `FpcEngineAdapter.dll` complete Windows Hello authorization end-to-end.

### 1.4 Retail `ntoskrnl.exe` ARM32 ABI & Hardware Safety Invariants
- **`MmGetPhysicalAddress` (`ntoskrnl!0x004acc9c`)**: Verified in retail `ntoskrnl.exe` to return 8-byte `union PHYSICAL_ADDRESS` via **hidden `sret` pointer in `r0`** with `BaseAddress` in `r1`. Confirmed in compiled `op3f_cb_ta_shbuf_cmd` (`add r0, sp, #0xa0; mov r1, r9; blx r2`).
- **`MmAllocateContiguousMemorySpecifyCache` (`ntoskrnl!0x004b7b0c`)**: Confirmed 8-byte aligned register-pair (`r2:r3 = Lowest`) + stack (`[sp+0..7]=Highest`, `[sp+8..15]=Boundary`, `[sp+16]=MmNonCached`) match.
- **`IoAcquireCancelSpinLock` (`ntoskrnl!0x004c1764`)**: Writes 1-byte `KIRQL` via `strb r0, [r4]`; `KIRQL` is strictly `uint8_t` (`UCHAR`).
- **Coexistence with `op3touch.sys` Home button**: Zero SPMI, USB QSCRATCH, Display GPIO 26, or Touch/Key/Amp/Battery QUP MMIO; checks GPIO 14 before touching power; defers initial probe 3.0 s; pins all QcTrEE SMCs to CPU0 under `ta_mutex`; always re-arms `cmd 0x0C` (`FPC_WAKE_SETUP`).

---

## 2. Offline Verification Summary
- **Compiler**: Clang `thumbv7-pc-windows-msvc` `-O2 -ffreestanding -fno-builtin -mno-implicit-float -Wall -Wextra -Werror` (0 warnings, 0 errors).
- **PE & Disassembly (`verify_op3fpcwbdi.py`)**: `40,960 B`, `IMAGE_SCN_MEM_NOT_PAGED` on `.text`/`.rdata`, valid PE `CheckSum`, `200` relocs (`196` `THUMB_MOV32`, **0 page-straddles**), **`43/43` retail W10M exports**, **0 VFP/NEON**, **0 `LDREX/STREX`**, **0 compiler libcalls**, **all stack offsets 4B-aligned**, **0 forbidden MMIO**.
- **Host Unit Tests (`test_op3fpcwbdi.c`)**: **12/12 suites PASS on BOTH `gcc` and `clang` (`-Wall -Wextra -Werror`)** — FIPS 180-4 SHA-256, RFC 4231 HMAC-SHA256, zero-key HAT, `PCP_HMAC_AUTH_SIGNATURE`, full mock OP3 TA multi-touch enrollment, multi-chunk `> 64 KiB` `secure.db` save/load + simulated reboot restore, older-snapshot non-clobber, deletion filtering, `CreateKey` size negotiation, `METHOD_BUFFERED` in-place aliasing, and zero heap leaks.
- **Hive Stager (`stage_op3fpcwbdi_hive.py`)**: Tested against live Run 138 `post_r138\SYSTEM.replayed` in all modes (`stage2 --acpi-only` + 2-pass idempotent, `stage2`, `stage1 --acpi-only`), strict `+0 B` growth, full `hbin`/cell walk PASS. Writes `Class="Biometric"`, **`Exclusive=1`** (proven required by `wbiosrvc.dll!0x1002612e..0x1002614c` `DevObjGetDeviceRegistryProperty(SPDRP_EXCLUSIVE=0x1A)` — otherwise `WbioSrvc` rejects the sensor with `0x800703F3`/Event `1110`), and **`Security`** (72 B `D:P(A;;GA;;;BA)(A;;GA;;;SY)` from HP `FpcSpb` `0019`), while preserving `ACPI\OP3F1020\0\LogConf` & `Properties`. `op3fpcwbdi.sys` also passes `Exclusive=1` to `IoCreateDevice` and calls `op3f_ensure_blsp1_clocks()` before every QcTrEE command.
- **TWRP Stager (`stage_op3fpcwbdi.sh`)**: LF-only, `sh -n` clean, `MOCK_NO_MOUNT=1` full stage + `--driver-only` + `--rollback` PASS with NTFS inode preserved.

---

## 3. Staging Instructions (Live Boot / Run 137+)

### Step 1: Patch `SYSTEM` hive offline (on PC)
For **Grand Master v1/v2 DSDT** (where `ACPI\OP3F1020\0` is already in DSDT — **recommended**):
```powershell
python stage_op3fpcwbdi_hive.py patch --mode stage2 --acpi-only <in_SYSTEM> <out_SYSTEM>
```
For zero-DSDT-change builds (without `Device (FPNT)`):
```powershell
python stage_op3fpcwbdi_hive.py patch --mode stage2 <in_SYSTEM> <out_SYSTEM>
```
*(Pass `--mode stage1` if you want the Stage-1 `WinBioSensorAdapter.dll` probe fallback.)*

### Step 2: Stage onto `sda16` in TWRP 3.7.0
Push `op3fpcwbdi.sys` and patched `SYSTEM.op3fpcwbdi` to `/tmp/` in TWRP, then run:
```sh
sh /tmp/stage_op3fpcwbdi.sh                 # WOF-safe driver + in-place NTFS SYSTEM hive
sh /tmp/stage_op3fpcwbdi.sh --driver-only   # Upgrade op3fpcwbdi.sys ONLY (zero SYSTEM touch)
sh /tmp/stage_op3fpcwbdi.sh --rollback      # Restore SYSTEM.pre_op3fpcwbdi & remove driver
```

---

## 4. Expected Live Telemetry (`HKLM\SYSTEM\CurrentControlSet\Services\op3fpcwbdi\Parameters`)
- **Boot & Probe**: `Stage=5`, `ProtocolStage=2`, `ProbeDone=1`, `SensorReady=1`, `SensorWidth=56`, `SensorHeight=192`, `TaInitRc=0`, `TaInfoRc=0`, `SelfTestRc=0`, `WakeRearmRc=0`, `WbdiIfRc=0`.
- **WbioSrvc Attach**: `IoctlGetAttrCount >= 1`, `IoctlGetStatusCount >= 1`, `HpBridgeCount >= 1` (`HpBridgeWord0=9, HpBridgeWord1=2` -> `HpBridgeLastStatus=0`).
- **Windows Hello Enroll & Unlock**: `HpAuthOk >= 1`, `HpAuthFail=0`, `HpCaptureOk >= 1`, `HpEnrolComplete >= 1`, `HpDbSaveCount >= 1`, `HpIdentifyCount >= 1`, `HpIdentifyMatches >= 1`.
