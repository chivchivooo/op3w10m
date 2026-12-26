#!/usr/bin/env bash
# Build the OnePlus 3 Windows 10 Mobile boot image, Grand Master v3.
#
# v3 = all v2 layers (../grand_master_v2/layers) + the patches in layers/ + a
# patched PCIe driver in the UEFI volume. See README.md for what each one does.
#
# Your own files in $PROPRIETARY_DIR (not in git):
#   elite-x3-uefi-nopatch.fd   HP Elite x3 32-bit UEFI volume (0x180000 bytes)
#   mcfg.acp facp.acp facs.acp madt.acp gtdt.acp csrt.acp   HP Elite x3 PLAT/ACPI/
#   stock-dtb-section.bin      OnePlus 3 device tree section of the stock kernel
#   stock-ramdisk.gz           OnePlus 3 stock boot ramdisk
#   aboot.img                  OnePlus 3 stock aboot
# Tools: clang, lld, llvm, iasl, patch, python3, EDK2 LzmaCompress, mkbootimg.
#   LZMA_COMPRESS=/path/to/LzmaCompress
#   MKBOOTIMG_CMD="python3 /path/to/mkbootimg.py"
#
# Output in $OUT_DIR: op3_w10m_grand_master_v3.img and dsdt_grand_master_v3.aml/.dsl

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
V2="$REPO_ROOT/boot/grand_master_v2/layers"
V3="$SCRIPT_DIR/layers"
PROPRIETARY_DIR="${PROPRIETARY_DIR:-$REPO_ROOT/proprietary}"
OUT_DIR="${OUT_DIR:-$REPO_ROOT/out/grand_master_v3}"

for req in elite-x3-uefi-nopatch.fd mcfg.acp facp.acp facs.acp madt.acp gtdt.acp csrt.acp \
           stock-dtb-section.bin stock-ramdisk.gz aboot.img; do
    if [[ ! -f "$PROPRIETARY_DIR/$req" ]]; then
        echo "ERROR: missing $PROPRIETARY_DIR/$req (set PROPRIETARY_DIR)" >&2
        exit 1
    fi
done
PROPRIETARY_DIR="$(cd "$PROPRIETARY_DIR" && pwd)"
mkdir -p "$OUT_DIR"
OUT_DIR="$(cd "$OUT_DIR" && pwd)"

WORK="$(mktemp -d /tmp/op3-grand-master-v3.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT
BS="$WORK/native/bootshim32"

echo "=== [1/5] Checking the layer files ==="
sha256sum --quiet -c - <<EOF
2a0c008c8373a8478173f84c30bb911e075e6691e4c46b2b6f8041bdb5a51445  $V2/op3_hwn1.asli
3caa0407b56e9e8d2a09c048c0daf25cc0cf3f462cab7f959fe956a082dd7dad  $V2/op3_bt_fix.patch
f8cb8ceb70fe27fecf623c3d73e8733c1d78151c7f42153fb1c261b919ce29df  $V2/op3_bt_rev1_only.patch
421d1a2406dbb0d92ba4a0d51726730efdffd916fb82fe05480db9095f28ba25  $V2/op3_audio_mbhc_op3.patch
37ce323da973337e671cc65b0a6fe3487067e436788be270ba310d9d7d6bfd01  $V2/op3_dsdt_sensors.patch
6909337a53dae30b685e63d032f4d469a5630ff0440368ba2c1c3821a3fbd8d9  $V2/op3_scss_sen1.asli
8d3caba2991fd3b38ab333e07b83743e908ef9362f15a23c25c7b524b0134926  $V2/op3_scss_spcc.asli
5cdb455124f7756e17d7617067ef824a452bacc6e7eccb2a7db2771c42556c77  $V2/op3_display_sleep_rails.patch
6ae1c030dfa8be79da8f498afe0e7953b8b1f82db6b2b68b828306cdf41fbed7  $V2/op3_usb_urs0_otg.patch
8ebbc3687706ec1d2603ba3494ccbab251053bbea6bc2b2ce4fea454c5d2d605  $V2/op3_cam_stage1.asli
1780b964e796f75775fc0c4920c6113434145fc9adf7d452234696f6d18cffb4  $V2/op3_cam_stage1_pep_v2.asli
abab7231c040e1047680b088577f043acefd403cbb739e754024ac34b49fa001  $V2/op3_wifi_pcie0_fix_v2.patch
e6d790baa18c05ef7503bfe78dc9cb7233529c572db8b40812cd0cda3a46bca6  $V2/op3_modem_gps_v2.asli
3a247223025ba08d323a8e380f0d8c7839543eae16e898d2d71fe76a4a156247  $V2/op3_modem_spcc.asli
dee2eb188a37f4796a72d9828c972daa14f371dd6804b63f5b1cbe12a60769df  $V2/op3_modem_pep_scopes.asli
285f28d41e329230246ac9fef601a3aba78f265526874f1559cf5828934af153  $V2/op3_nfc.asli
6f5c7d9dd4d5b971f44075556be1c56859ee640bce8676a0d089a0bec7497223  $V2/op3_nfc_bsmd.asli
ad962825a1a09c5ea5363c7ffd19c439251785bd2f90904fce6ba5a44b141e8c  $V2/op3_nfc_pep_scopes.asli
92b56d9ac692699da3fe0b03e95d785e2dbe5120a13b0a88b889bbc163095780  $V2/op3_nfc_touchkey_coexist.patch
63831d0b7413d34e68638240e2b7a2f263bc53a2244d72d8448092c132de1c45  $V2/op3_cam_imx179.asli
40513997ea40cb905d98b61d3946e3612d4336456f26a434b1a590f0aa47a52d  $V2/op3_cam_imx298.asli
873191a6bac04a3412c601f37c30180b34bc4795dedbaf751075d9be189044ef  $V2/op3_cam_avs0_v2.asli
d67436eee5779637cc04cc0ec7e8bd773c636ff8c928b4fb3d62c9b95facab75  $V2/op3_cam_dual_pep.asli
2fbc8ecd4f01f31845fa6e5cd0e6f02cc3ffc065ff49d7137f11617d05392046  $V2/op3_tsens_thermal.asli
af9b66df5bcd5b3aaca887e3d14a2f73e00790e8de96f26fed5e078cf3daf79b  $V2/op3_fpnt_op3f1020.asli
0ae9a51b589150b2aa25bc99cf1d1413921b91248f567eff4c5a59e7da594997  $V2/op3_grand_master_wire.patch
c8769b8e3af66f4af7e00826dfec780b8914ae0e3c0cdcb10e199027593e49e6  $V2/op3_unguarded_notimeout.patch
f53d2e3f9e8cdb2626836bca3bcc22582c1a0efdd29bdfed342e78da2bf66e7f  $V3/01_display_wake.patch
56cbd5a497aaab20561337011e1145bf811500483b78e193e94df52c089759be  $V3/02_pcie_low_power.patch
c6b6c96110ee688e151945b5801783ba55cebf070640bbb02282f7ac63467475  $V3/03_usb_low_power.patch
40ee35515e4cff74dbecbb8035c2b99ffe120047102179ed17a211af60deedbe  $V3/04_usb_vbus_notify.patch
775eb551e006cfc61da69be38fa3215b17613aa9c393245994204ac0e381aceb  $V3/05_boot_shim.patch
d14be7d4484c5c8d4851e46bae7b83b205fd142397203367a75cc60b514debd2  $V3/06_pep_order.patch
fa6811eec9e4091a0f64997d29548afc134e2d76ea8eae83b684593b95e8daa6  $V3/07_cpu_idle_states.patch
e2980ae3d3c134036e836b5cbf5f423cda3f1c6c65a1231e8e14a653cb0a3167  $V3/08_cpu_thermal_deps.patch
87b728d432e3460a412ec630ea3388a3c9b0d0e70ca8ea2961c2c7686820a486  $V3/09_modem_bus_votes.patch
a1f8005a0b999506505662ef294be2426a9d4b0c0f157d337616e9373749d8ce  $V3/10_blsp_clock_balance.patch
ee5a922132a204b6bca56f78511ff2965af91b2a705e1c0d6587663afe3cc9f5  $V3/11_ufs_phy_rails.patch
f09c8849e1ded332c8eeb194421b4cb72c631aa78f2d952703895a9c48adeda0  $V3/12_ufs_refclk.patch
740137af6cf75072107d4df497349212fec2a80c394f13f0635fcb0959ac19f5  $V3/13_nfc_clock.patch
7349b1e8ce5d38b6b07f7b0e9e66ff0a66e1f06d6d1e6d52eef9844ebebaa883  $V3/14_nfc_rf_settings.patch
7b48309a3a36394c7980f9674b6056d1a8151ad5b7037ccbf73287b583c2161d  $V3/15_camera_gpio39.patch
e2dfe5ed409154fb18de10cbb6915da21e1dac853a89a26e6103adb7324a3503  $V3/op3_bc_ramoops.c
71309de0edde90dba40845654ecf28de62a452ffaeb0002570e295754e34f2bb  $V3/op3_bc_ramoops_stub.S
EOF

echo "=== [2/5] Preparing the source tree ==="
mkdir -p "$BS" "$WORK/native/out" "$WORK/dtb" "$WORK/backup" "$WORK/w10m/ffu-extract/PLAT/ACPI"
ln -s "$PROPRIETARY_DIR/stock-dtb-section.bin" "$WORK/dtb/stock-dtb-section.bin"
ln -s "$PROPRIETARY_DIR/stock-ramdisk.gz" "$WORK/dtb/stock-ramdisk.gz"
ln -s "$PROPRIETARY_DIR/aboot.img" "$WORK/backup/aboot.img"
for t in mcfg facp facs madt gtdt csrt; do
    ln -s "$PROPRIETARY_DIR/$t.acp" "$WORK/w10m/ffu-extract/PLAT/ACPI/$t.acp"
done
ln -s "$REPO_ROOT/boot/vec32" "$WORK/native/vec32"
python3 "$SCRIPT_DIR/patch_pciedxe_l1ss.py" \
    --input "$PROPRIETARY_DIR/elite-x3-uefi-nopatch.fd" \
    --output "$WORK/native/out/elite-x3-uefi-nopatch.fd" | tail -n 1

for f in "$REPO_ROOT/boot/bootshim32"/*.{c,S,h,ld,asl,asli,sh}; do
    [[ -f "$f" ]] && cp "$f" "$BS/"
done

# Materialize 512 B 8x8 ASCII bitmap font from plain-text con_font.hex
python3 - "$REPO_ROOT/boot/bootshim32/con_font.hex" "$WORK/native/bootshim32/con_font.bin" <<'PY'
import pathlib, sys
lines = [ln.strip() for ln in pathlib.Path(sys.argv[1]).read_text().splitlines() if ln.strip()]
raw = bytes.fromhex("".join(lines))
assert len(raw) == 512
pathlib.Path(sys.argv[2]).write_bytes(raw)
PY

chmod +x "$BS"/*.sh

echo "=== [3/5] Applying the v2 layers ==="
cp "$V2/op3_hwn1.asli" "$WORK/native/bootshim32/op3_hwn1.asli"
cp "$V2/op3_scss_sen1.asli" "$WORK/native/bootshim32/op3_scss_sen1.asli"
cp "$V2/op3_scss_spcc.asli" "$WORK/native/bootshim32/op3_scss_spcc.asli"
cp "$V2/op3_cam_stage1.asli" "$WORK/native/bootshim32/op3_cam_stage1.asli"
cp "$V2/op3_cam_stage1_pep_v2.asli" "$WORK/native/bootshim32/op3_cam_stage1_pep.asli"
cp "$V2/op3_modem_gps_v2.asli" "$WORK/native/bootshim32/op3_modem_gps.asli"
cp "$V2/op3_modem_spcc.asli" "$WORK/native/bootshim32/op3_modem_spcc.asli"
cp "$V2/op3_modem_pep_scopes.asli" "$WORK/native/bootshim32/op3_modem_pep_scopes.asli"
cp "$V2/op3_nfc.asli" "$WORK/native/bootshim32/op3_nfc.asli"
cp "$V2/op3_nfc_bsmd.asli" "$WORK/native/bootshim32/op3_nfc_bsmd.asli"
cp "$V2/op3_nfc_pep_scopes.asli" "$WORK/native/bootshim32/op3_nfc_pep_scopes.asli"
cp "$V2/op3_cam_imx179.asli" "$WORK/native/bootshim32/op3_cam_imx179.asli"
cp "$V2/op3_cam_imx298.asli" "$WORK/native/bootshim32/op3_cam_imx298.asli"
cp "$V2/op3_cam_avs0_v2.asli" "$WORK/native/bootshim32/op3_cam_avs0.asli"
cp "$V2/op3_cam_dual_pep.asli" "$WORK/native/bootshim32/op3_cam_dual_pep.asli"
cp "$V2/op3_tsens_thermal.asli" "$WORK/native/bootshim32/op3_tsens_thermal.asli"
cp "$V2/op3_fpnt_op3f1020.asli" "$WORK/native/bootshim32/op3_fpnt_op3f1020.asli"
cd "$WORK"
patch -p1 --fuzz=0 < "$V2/op3_bt_fix.patch"
patch -p1 --fuzz=0 < "$V2/op3_bt_rev1_only.patch"
patch -p1 --fuzz=0 < "$V2/op3_audio_mbhc_op3.patch"
patch -p1 --fuzz=0 < "$V2/op3_dsdt_sensors.patch"
patch -p1 --fuzz=0 < "$V2/op3_display_sleep_rails.patch"
patch -p1 --fuzz=0 < "$V2/op3_wifi_pcie0_fix_v2.patch"
patch -p1 --fuzz=0 < "$V2/op3_nfc_touchkey_coexist.patch"
patch -p1 --fuzz=0 < "$V2/op3_usb_urs0_otg.patch"
# Switch CAMP.INFO 0x02010300 -> 0x01010300 (Dual Camera: Rear CAMS=CSID0/CCI0 + Front CAMF=CSID1/CCI1)
python3 - "$WORK/native/bootshim32/op3_cam_stage1.asli" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
raw = p.read_bytes()
old = b"Return (0x02010300)"
new = b"Return (0x01010300)"
assert raw.count(old) == 1, f"Expected 1 occurrence of CAMP.INFO 0x02010300, found {raw.count(old)}"
p.write_bytes(raw.replace(old, new, 1))
PY

patch -p1 --fuzz=0 < "$V2/op3_grand_master_wire.patch"
patch -p1 --fuzz=0 < "$V2/op3_unguarded_notimeout.patch"

echo "=== [4/5] Applying the v3 patches ==="
for p in "$V3"/*.patch; do
    patch -p1 --fuzz=0 < "$p"
done
cp "$V3/op3_bc_ramoops.c" "$V3/op3_bc_ramoops_stub.S" "$BS/"

# Allow overriding mkbootimg command if installed in a custom location
if [[ -n "${MKBOOTIMG_CMD:-}" ]]; then
    python3 - "$WORK/native/bootshim32/build_sec_ae0.sh" "$MKBOOTIMG_CMD" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
txt = p.read_text()
old = "/root/op3-venv/bin/python3 /root/Mu-Silicium/Resources/Scripts/mkbootimg.py"
assert old in txt
p.write_text(txt.replace(old, sys.argv[2], 1))
PY
fi


echo "=== [5/5] Building the image ==="
BUILD_ENV=(
    OP3_KERNEL_GUARD=0
    OP3_GUARD_RESERVED=0
    OP3_GUARD_PANEL_KICK=0
    OP3_GUARD_WIDE=0
    OP3_BUGCHECK_SHOW=0
    OP3_PEP_3CPU=0
    OP3_GOP_NO_AUTOREFRESH=1
    OP3_WINDOWS_ACPI=1
    OP3_WINDOWS_OP3_TIMER=1
    OP3_WINDOWS_ARCH_TIMER_ONLY=0
    OP3_WINDOWS_OP3_GIC=1
    OP3_WINDOWS_MIN_DSDT=1
    OP3_WINDOWS_UFS_IN_DSDT=1
    OP3_WINDOWS_UFS_MAP_PHY=1
    OP3_TOUCH_ENABLE=1
    OP3_TOUCHKEY_ENABLE=1
    OP3_TOUCHKEY_SPB=1
    OP3_QC_PLATFORM_ENABLE=1
    OP3_PEP_NO_CPR_AGING=1
    OP3_PEP_NO_GFX_CPR=1
    OP3_PEP_EMPTY_LDRS=1
    OP3_GPU_ENABLE=1
    OP3_GPU_TREE=1
    OP3_DCS_BRIGHTNESS=1
    OP3_AUDIO_ENABLE=1
    OP3_SIDE_KEYS=1
    OP3_RTC_ENABLE=1
    OP3_HAPTICS=1
    OP3_RGB=1
    OP3_USB_PERIPHERAL=1
    OP3_BLUETOOTH=1
    OP3_WIFI_ENABLE=1
    OP3_WIFI_COLD=1
    OP3_WIFI_STRAP=1
    OP3_WIFI_MMU9=0
    OP3_SENSORS_ENABLE=1
    OP3_MODEM_ENABLE=1
    OP3_NFC_ENABLE=1
    OP3_CAM_STAGE1=1
    OP3_CAM_IMX298=1
    OP3_CAM_IMX179=1
    OP3_CAM_AVS0=1
    OP3_CAM_DUAL_PEP=1
    OP3_TSENS_THERMAL=0
    OP3_FPC_WBDI_ENABLE=1
    OP3_CI_DEV=1
    OP3_BC_RAMOOPS=1
    OP3_GOP_720P=1
)
cd "$BS"
env "${BUILD_ENV[@]}" ./build_sec_ae0.sh 39b6 --windows-boot > "$OUT_DIR/build.log" 2>&1 \
    || { tail -n 40 "$OUT_DIR/build.log" >&2; exit 1; }

IMG="$(grep -oE "$WORK/native/out/[^ ]+\.img" "$OUT_DIR/build.log" | tail -n 1)"
[[ -n "$IMG" && -f "$IMG" ]] || { echo "ERROR: no image was built, see $OUT_DIR/build.log" >&2; exit 1; }
cp "$IMG" "$OUT_DIR/op3_w10m_grand_master_v3.img"
cp "$BS/op3_minimal_dsdt.aml" "$OUT_DIR/dsdt_grand_master_v3.aml"
cd "$OUT_DIR"
iasl -d dsdt_grand_master_v3.aml > disassembly.log 2>&1
sha256sum op3_w10m_grand_master_v3.img dsdt_grand_master_v3.aml
