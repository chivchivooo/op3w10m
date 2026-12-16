# OnePlus 3 Dual Camera Binary Patchers (`IMX298` Rear + `IMX179` Front)

These clean-room Python patchers transform retail HP Elite x3 ARM32 camera sensor drivers (extracted from your own HP Elite x3 W10M FFU) into factory-calibrated OnePlus 3 drivers using the sensor register tables from your own OnePlus 3 Android `/system/vendor/lib/` libraries.

## Inputs Required (User-Supplied, Not Included in Git)

| Role | Retail HP Elite x3 Driver (`MainOS\Windows\System32\Drivers\`) | OnePlus 3 Stock Android Library (`/system/vendor/lib/`) |
| --- | --- | --- |
| **Rear 16 MP Sony IMX298** | `qccamrearsensor_ov16860_16m_bayer8996.sys` (`b6085558…`) | `libmmcamera_imx298.so` (`dd3b7cff…`) |
| **Front 8 MP Sony IMX179** | `qccamfrontsensor_imx268_8m_bayer8996.sys` (`c890d1bf…`) | `libmmcamera_imx179.so` (`5a72efe0…`) |

## Usage

```bash
# Rear 16 MP Sony IMX298 -> verified SHA-256 fb5ba876b34ec2254104453ac2355d830d955b85f84954e6ebf0577987f90e54
python3 patch_ov16860_to_imx298.py \
  --retail /path/to/qccamrearsensor_ov16860_16m_bayer8996.sys \
  --op3-lib /path/to/libmmcamera_imx298.so \
  --output qccamrearsensor_imx298_op3.sys

# Front 8 MP Sony IMX179 -> verified SHA-256 90e9a3f6a477f97b60641ee93d8cc38b02ec0db7d20f7753b8065e077ccd7f4d
python3 patch_imx268_to_imx179_v2.py \
  --retail /path/to/qccamfrontsensor_imx268_8m_bayer8996.sys \
  --op3-lib /path/to/libmmcamera_imx179.so \
  --output qccamfrontsensor_imx179_op3_stream.sys
```

## ACPI & PEP Dependencies (`grand_master_v2`)

Both sensors require the Grand Master v2 ACPI stack:
- `Device (MMU5)` (`ACPI\QCOM2400\5`, `0x00D60000` CPP SMMU) + `GPU0.AVS0`/`CHDV` (`op3_cam_avs0_v2.asli`) to unlock `DISPLAY\QCOM_AVStream_8996` (`KSCATEGORY_VIDEO_CAMERA`) with zero modifications to retail `qccamavs8996.sys`.
- `op3_cam_stage1_pep_v2.asli` (removes HP's `TLMMGPIO 0x0E` MCLK1 entry so OnePlus 3's `FPC1020 1V8_EN` on GPIO 14 is never clobbered).
- `CAMP.INFO = 0x01010300` (Dual camera: Rear `CAMS` on `CSID0`/`CCI0`, Front `CAMF` on `CSID1`/`CCI1`).
