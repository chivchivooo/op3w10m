# OP3 W10M — Safe HP Bloatware & OEM Cleanup (`hp_debloat/`)

Clean, zero-corruption removal of **all 11 HP Inc. (`AD2F1837.*` / `v10z8vjag6ke6`) UWP apps** (plus optional HP-preinstalled **WinZip Universal OEM**), HP Start-screen default tiles, and verification that all HP OEM services/drivers remain disabled — while keeping every Qualcomm/OnePlus hardware driver, Windows OS component, Settings, Store, Camera, Groove, Phone, **Microsoft Continuum** (`42EB8343`), **Microsoft MiracastView** (`906BEEDA`), `VCLibs`/`.NET.Native`, and `rtuarm32w10hp` (USB-C Ethernet) 100% intact.

---

## 1. Why Native `PackageManager` Over `IpOverUsb` (Zero-Corruption Architecture)

Direct offline deletion of `WindowsApps` folders or manual registry surgery leaves orphaned rows across 6 tightly coupled W10M stores (`StateRepository-Machine.srd`, `StateRepository-Deployment.srd`, `SOFTWARE\Classes\Local Settings\...\PackageRepository`, `SecurityManager`, Start `TileDataLayer`, and `DefApps\AppData\Local\Packages`).

Instead, we invoke W10M's official **`Windows.Management.Deployment.PackageManager.RemovePackageAsync`** live over USB loopback via **`WebManagement.exe`** (Windows Device Portal) over the host's already-running **`IpOverUsbSvc`** (`[Web] 127.0.0.1:10080 -> 127.0.0.1:80`).

### Binary Proofs (`WebManagement.exe`, `WebManagement.Authentication.dll`, `AppXDeploymentServer.dll`, 10.0.14393.953)
1. **Service & Loopback Config (`WebManagement.exe` VA `0x448e44`, `0x44e304..0x44e33c`)**:
   - `SYSTEM\ControlSet001\Services\WebManagement\Start = 2` (Auto; stock `4`).
   - `SOFTWARE\Microsoft\Windows\CurrentVersion\WebManagement\Service`:
     `HttpPort=80`, `HttpsPort=443`, `EncryptionMode=2` (`-ClearLoopbackAndSSL`), `ProtectionMode=0` (no PIN/CSRF on loopback), `RequireDevUnlock=0`, `UseDefaultAuthorizer=0`, `UseDynamicPorts=0`.
2. **Bypassing `WebManagement.Authentication.dll` `307 -> /authenticate.htm` (`VA 0x100090be..0x10009110`, `0x100092bc..0x100092c8`)**:
   - `WebManagement.Authentication.dll` (`PinAuthenticator`) intercepts requests BEFORE routing and redirects to `/authenticate.htm` unless **`SOFTWARE\Microsoft\Windows\CurrentVersion\WebManagement\Authentication\Disabled = 1`** (`REG_DWORD`, sets `m_AuthEnabled = 0` at `[this+0x24]`, causing `CheckRequest` at `0x100092bc` to immediately return `0 = AUTHORIZED`) and **`DisableLockScreenCheck = 1`** (`[this+0x25] = 0`).
   - Verified `/api/app/` and `/api/appx/` are in `WebManagement.Authentication.dll`'s post-auth prefix allowlist (`0x10010000..+0x88`).
   - Restored cleanly to `Disabled = 0, DisableLockScreenCheck = 0` on `--disable`!
3. **Lifting the `NoUninstallFromStart` Policy Gate (`WebManagement.exe` VA `0x46c378`, `0x46db0c`, `0x46dee0..0x46df60`)**:
   - `DELETE /api/app/packagemanager/package?package=<PackageFullName>` (registered at `0x46ae6e` -> handler `0x46c040`) calls `CanUninstall` (`0x46db0c`) before calling `PackageManager.RemovePackageAsync` (`0x46c40c`) and awaiting completion synchronously (`0x46c4ac` -> HTTP `200 OK`).
   - Stock `SOFTWARE\Microsoft\Windows\CurrentVersion\WebManagement\Core\uninstallPolicies = 14` (`0b1110`): bit 3 (`0x46df1e`) checks `NoUninstallFromStart` (`Xap.Flags` bit 0 == 0), which blocks **HP Display Tools**, **HP Emergency Call**, and **HP Double Tap / Settings** (`Xap.Flags = 0x20000580`).
   - Setting **`uninstallPolicies = 0`** disables `WebManagement`'s gate cleanly (inline DWORD overwrite, 0-byte growth).
3. **`AppXDeploymentServer.dll` (`removeparameterprocessor.cpp` VA `0x100671d0..0x1006726a`)**:
   - All 11 HP packages in live `StateRepository-Machine.srd` have `Package.IsInbox = 0`, `PackageOrigin = 3` (Store), `Package.Flags = 0x0008` (bit `0x1000` = 0), and **0 external dependents** in `DependencyGraph`.
   - **Optional Fallback (`unlock_nonremovable_hp_srd.py`)**: If any shell/XAP layer still refuses removing the 3 `Xap.Flags = 0x20000580` apps (or to unlock the on-device Uninstall button), `unlock_nonremovable_hp_srd.py` flips ONLY those 4 `AD2F1837.*` `Xap.Flags` rows to `0x40000581` with full `PRAGMA integrity_check` + WAL truncate.

---

## 2. Exact Target Inventory (Live `StateRepository-Machine.srd` + Run 134 Hives)

### Removed by Default (11 HP Inc. Apps + 1 HP-Preinstalled WinZip OEM)
| # | Display Name | PackageFullName | Stock `Xap.Flags` | Background Tasks |
|---|---|---|---|---|
| 1 | HP 12C Financial Calculator for X3 | `AD2F1837.29906868EB4DC_1.0.1.0_arm__v10z8vjag6ke6` | `0x40000581` | 0 |
| 2 | HP Device Hub | `AD2F1837.HPGarage_2.2.2.0_arm__v10z8vjag6ke6` | `0x40000581` | **8** |
| 3 | HP Mobile Hardware Diagnostics | `AD2F1837.HPMobileHardwareDiagnostics_1.4.1.0_arm__v10z8vjag6ke6` | `0x40000581` | 0 |
| 4 | HP Picks | `AD2F1837.HPPicks_1.0.1.0_arm__v10z8vjag6ke6` | `0x40000581` | 0 |
| 5 | HP All-in-One Printer Remote | `AD2F1837.HPPrinterControl_65.1.190.0_arm__v10z8vjag6ke6` | `0x40000581` | 1 |
| 6 | HP Salesforce Launcher | `AD2F1837.HPSalesforceLauncher_1.0.1.0_arm__v10z8vjag6ke6` | `0x40000581` | 0 |
| 7 | HP Workspace | `AD2F1837.HPWorkspace_1.6.8.0_arm__v10z8vjag6ke6` | `0x40000581` | 0 |
| 8 | HP Elite X3 Registration | `AD2F1837.HPOOBEWinMobile_1.3.34.0_arm__v10z8vjag6ke6` | `0x20000581` | 1 |
| 9 | HP Display Tools | `AD2F1837.HPDisplayTools_1.0.25.0_arm__v10z8vjag6ke6` | `0x20000580` | **3** |
| 10 | HP Emergency Call | `AD2F1837.HPEmergencyCall_1.0.2.0_arm__v10z8vjag6ke6` | `0x20000580` | 0 (aboveLockScreen) |
| 11 | HP Double Tap / HP Settings | `AD2F1837.HPSettings_1.2.4.0_arm__v10z8vjag6ke6` | `0x20000580` | 0 (Settings->Extras) |
| 12 | WinZip Universal (OEM) *(opt-out `--keep-winzip`)* | `WinZipComputing.WinZipUniversalOEM_1.1.14.0_arm__3ykzqggjzj4z0` | `0x40000581` | AppService/FTA |

### Explicitly Protected (NEVER Removed)
- **`42EB8343-F0BF-4208-BCC6-52F5E308E81B_8wekyb3d8bbwe`** (**Microsoft Continuum**)
- **`906BEEDA-B7E6-4DDC-BA8D-AD5031223EF9_8wekyb3d8bbwe`** (**Microsoft MiracastView**)
- **`Microsoft.RemoteDesktop_8wekyb3d8bbwe`** (kept by default; pass `--include-rdp` only if desired)
- All `Microsoft.*` / `Windows.*` inbox apps (`Settings`, `Store`, `Camera`, `Groove`, `Phone`, `Edge`, `Messaging`, `VCLibs`, `.NET.Native`)
- All Qualcomm / OnePlus / NXP / Fingerprint drivers & `rtuarm32w10hp` (Realtek USB Ethernet, `Start=3`)

### HP Services & Hooks Audit (Run 134 Live Hives)
- `HPOEMNativeService`, `SystemHPToolSvc`, `hpiris`: **ALL ALREADY `Start=4` (DISABLED)** (asserted by `enable_device_portal_hive.py`).
- `DisplayToolsLauncher.dll`: **0 active registry hooks** (only inert CBS package metadata).
- Scheduled tasks: **0 HP scheduled tasks** in `TaskCache\Tree`.
- Start Layout (`Windows\System32\Layouts\1\LayoutModification.xml`): `LayoutModification_op3_clean.xml` strips all 5 HP tiles and renames `HP Group2` -> `Start` while keeping Microsoft Continuum + all OS/Office tiles in a collision-free 6-column grid.

---

## 3. Live Execution Procedure (For `@touch-smooth` / Operator)

### Step A — Enable Device Portal Offline (TWRP)
1. Take the latest replayed `SYSTEM` & `SOFTWARE` hives from the phone (always delta-patch the newest live hives!).
2. Run zero-growth hive prep on the host:
   ```powershell
   python enable_device_portal_hive.py `
     --system-in  <latest_SYSTEM.replayed>   --system-out  SYSTEM.wdp_enabled `
     --software-in <latest_SOFTWARE.replayed> --software-out SOFTWARE.wdp_enabled `
     --check-idempotent
   ```
3. Push `SYSTEM.wdp_enabled`, `SOFTWARE.wdp_enabled`, `LayoutModification_op3_clean.xml`, and `stage_hp_debloat_prep.sh` to `/tmp/hp_debloat_stage` in TWRP and run:
   ```sh
   STAGE_DIR=/tmp/hp_debloat_stage STAGE_MODE=enable /sbin/sh /tmp/hp_debloat_stage/stage_hp_debloat_prep.sh
   ```
   *(Optional fallback only if Step B reports any of the 3 `Xap.Flags=0x20000580` apps refused: run `unlock_nonremovable_hp_srd.py` on live-pulled `StateRepository-Machine.srd` and stage with `STAGE_SRD=1`.)*

### Step B — Boot W10M & Uninstall All HP Apps Live Over USB
1. Boot W10M normally with USB connected to Windows host (`IpOverUsbSvc` already running, `[Web]` forwards `127.0.0.1:10080 -> 127.0.0.1:80`).
2. Dry-run first to inspect live enumeration:
   ```powershell
   python remove_hp_apps_live.py --dry-run
   ```
3. Execute clean live removal (use `--keep-winzip` to keep WinZip):
   ```powershell
   python remove_hp_apps_live.py --report live_debloat_report.json
   ```
   *(Secondary fallback if WDP is unreachable: `python remove_hp_apps_live.py --backend winappdeploy --srd live_pull\StateRepository-Machine.srd`.)*
4. Confirm output reports `remaining_hp=0`, `critical_os_intact=6/6`, `all_ok=True`.

### Step C — Post-Debloat Hardening (Recommended, After Live Removal Succeeds)
> **Important**: Do **NOT** restore the pre-debloat `SOFTWARE` backup after live uninstall — live uninstall updated `SOFTWARE` to remove HP's `PackageRepository`/`SecurityManager` entries. Instead:
1. Reboot to TWRP, pull the fresh post-debloat `SYSTEM` + `SOFTWARE` (+ `.LOG1`/`.LOG2`), replay logs cleanly.
2. Disable Device Portal in-place on those **post-debloat** hives:
   ```powershell
   python enable_device_portal_hive.py --disable `
     --system-in  <post_debloat_SYSTEM.replayed>   --system-out  SYSTEM.wdp_disabled `
     --software-in <post_debloat_SOFTWARE.replayed> --software-out SOFTWARE.wdp_disabled `
     --check-idempotent
   ```
3. Stage via `STAGE_MODE=disable /sbin/sh /tmp/hp_debloat_stage/stage_hp_debloat_prep.sh`.

### Rollback (If Aborted Before Live Uninstall)
```sh
STAGE_MODE=rollback /sbin/sh /tmp/hp_debloat_stage/stage_hp_debloat_prep.sh
```
