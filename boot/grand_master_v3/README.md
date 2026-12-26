# Boot image, Grand Master v3

v3 is the [v2](../grand_master_v2/README.md) image plus the patches in `layers/`. It adds standby, a fourth CPU core, NFC settings and rear camera focus. All v2 layers are used as they are.

**Status:** used daily on one phone, with `fastboot boot` and flashed to `boot`. Once, after powering off with the USB cable in, the phone started Windows again by itself while the display still showed "goodbye". If that happens, hold Power until it goes off, and unplug the cable before powering off.

> Use v3 together with `op3touch.sys` from this repository, [`patch_qcpep.py`](../../patchers/qcpep_op3/patch_qcpep.py) and [`stage_standby_hive.py`](../../patchers/platform_hives/stage_standby_hive.py). Do not use `stage_standby_hive.py` with the v2 image: the phone can reset in standby.

## Patches

| Patch | What it does |
|---|---|
| `01_display_wake` | Correct picture after the display wakes up |
| `02_pcie_low_power` | Wi-Fi's PCIe port may enter low power |
| `03_usb_low_power` | USB no longer blocks standby |
| `04_usb_vbus_notify` | Cable attach and detach events, sent by `op3touch.sys` |
| `05_boot_shim` | No reset guard, so Windows gets the fourth core; clean shutdown; bugcheck code saved to `ramoops` |
| `06_pep_order` | GPIO controller starts right after the power driver |
| `07_cpu_idle_states` | CPU idle states that the OnePlus firmware accepts |
| `08_cpu_thermal_deps` | CPUs start after the power driver |
| `09_modem_bus_votes` | Bus and memory clocks for the modem |
| `10_blsp_clock_balance` | Fixes bugcheck `0x14E` |
| `11_ufs_phy_rails` | Storage PHY supplies stay on |
| `12_ufs_refclk` | Storage reference clock stays on. The link sleep in `op3touch.sys` needs it |
| `13_nfc_clock`, `14_nfc_rf_settings` | NFC clock and the OnePlus 3 RF settings |
| `15_camera_gpio39` | Power for the rear camera's focus and OIS chip |

`patch_pciedxe_l1ss.py` changes two instructions in the UEFI PCIe driver, so the Wi-Fi link does not use L1.1 and L1.2. The build runs it for you.

## Build

Linux or WSL2 with `clang`, `lld`, `llvm`, `iasl`, `patch`, `python3`, [mkbootimg](https://github.com/Project-Silicium/Mu-Silicium) and `LzmaCompress` from EDK2 BaseTools.

Put your own files into one folder:

| File | From |
|---|---|
| `elite-x3-uefi-nopatch.fd` | HP Elite x3 32-bit UEFI volume |
| `mcfg.acp`, `facp.acp`, `facs.acp`, `madt.acp`, `gtdt.acp`, `csrt.acp` | HP Elite x3 `PLAT/ACPI/` |
| `stock-dtb-section.bin`, `stock-ramdisk.gz`, `aboot.img` | OnePlus 3 |

```bash
PROPRIETARY_DIR=/path/to/files \
OUT_DIR=./out/grand_master_v3 \
LZMA_COMPRESS=/path/to/LzmaCompress \
MKBOOTIMG_CMD="python3 /path/to/mkbootimg.py" \
bash boot/grand_master_v3/build_grand_master_v3.sh
```

With clang 23.1.5 the result is:

| File | SHA-256 |
|---|---|
| `op3_w10m_grand_master_v3.img` | `4d142f92ee46a6731923a569169a6b7c474895539385b086ea6c7b7c6786b489` |
| `dsdt_grand_master_v3.aml` | `b38ec97c6185c81370241d0d6f5390630b1cf327fb7e349b5d91421453cd4822` |

Other compiler versions can give a different image.
