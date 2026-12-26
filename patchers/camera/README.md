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
  --in-sys /path/to/qccamrearsensor_ov16860_16m_bayer8996.sys \
  --from-libmmcamera /path/to/libmmcamera_imx298.so \
  --out-sys qccamrearsensor_imx298_op3.sys

# Front 8 MP Sony IMX179 -> verified SHA-256 90e9a3f6a477f97b60641ee93d8cc38b02ec0db7d20f7753b8065e077ccd7f4d
python3 patch_imx268_to_imx179_v2.py \
  --in-sys /path/to/qccamfrontsensor_imx268_8m_bayer8996.sys \
  --from-libmmcamera /path/to/libmmcamera_imx179.so \
  --out-sys qccamfrontsensor_imx179_op3_stream.sys
```

## Step 2: Colors, Focus and Front Camera Detection

The drivers above are not enough: the rear picture has a violet haze and no working focus, and the front sensor is often not detected. Run the second step on their output. It also needs `libchromatix_imx298_common.so`, `libchromatix_imx298_default_preview.so` and `libois_rohm_bu63165gwl.so` from the OnePlus 3, all in one folder.

```bash
pip install capstone keystone-engine pefile

# Rear -> SHA-256 cc989b22fed47eb249dcd35404d99a280d820b802fedace1a2dcbeb09223cca2
python3 patch_imx298_color_af.py \
  --in-sys qccamrearsensor_imx298_op3.sys \
  --op3-lib-dir /path/to/op3-libs \
  --out-sys qccamrearsensor_ov16860_16m_bayer8996.sys

# Front -> SHA-256 817c8b212f4853c13abcdc70726d0d3227f31c2040ec06729dc8de6a634c712f
python3 patch_imx179_id_mask.py \
  --in-sys qccamfrontsensor_imx179_op3_stream.sys \
  --out-sys qccamfrontsensor_imx179_op3_v3.sys

# Front, connects the decoder to the right receiver -> SHA-256 bdbe1c6b17901a584b9f5d58ee9b18c8db8342155cdd7a5a05879b4463899045
python3 patch_imx179_phy_select.py \
  qccamfrontsensor_imx179_op3_v3.sys \
  qccamfrontsensor_imx268_8m_bayer8996.sys

# Focus chip start-up, camera bus driver from the HP image -> SHA-256 51a3f9282016e2be663e4aacc141d7fabe5a6bda01efd0c78f69ff76b5434742
python3 patch_cci_clock_stretch.py \
  /path/to/qccamplatform8996.sys \
  qccamplatform8996.sys
```

Focus needs the `boot/grand_master_v3` image. The flashlight needs [pmi8996_flash](../pmi8996_flash/) too.

**Status:** both cameras give a picture on the phone. Without `patch_imx179_phy_select.py` the front camera fails with error `0xE801000C`. Without `patch_cci_clock_stretch.py` the rear camera opens 3-5 seconds later and its focus chip does not start every second time.

If the Camera app was used before the front camera worked, it remembers that there is only one camera and shows no switch button. Its saved settings then have to be reset.

## ACPI & PEP Dependencies (`grand_master_v2`)

Both sensors require the Grand Master v2 ACPI stack:
- `Device (MMU5)` (`ACPI\QCOM2400\5`, `0x00D60000` CPP SMMU) + `GPU0.AVS0`/`CHDV` (`op3_cam_avs0_v2.asli`) to unlock `DISPLAY\QCOM_AVStream_8996` (`KSCATEGORY_VIDEO_CAMERA`) with zero modifications to retail `qccamavs8996.sys`.
- `op3_cam_stage1_pep_v2.asli` (removes HP's `TLMMGPIO 0x0E` MCLK1 entry so OnePlus 3's `FPC1020 1V8_EN` on GPIO 14 is never clobbered).
- `CAMP.INFO = 0x01010300` (Dual camera: Rear `CAMS` on `CSID0`/`CCI0`, Front `CAMF` on `CSID1`/`CCI1`).
