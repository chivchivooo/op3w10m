#!/usr/bin/env bash
# build_grand_master_v2.sh — Reproducible, isolated all-in-one builder for the
# OnePlus 3 (MSM8996) Windows 10 Mobile GRAND ALL-IN-ONE MASTER v2 IMAGE.
#
# Combines all 8 live-verified ACPI/UEFI layers:
#   1. Core Stack: Haptics HWN1, BT BTH0 Rev=1 + BSMD/EWMD, 3.5mm MBHC,
#      SLPI Sensors SCSS/SEN1 + SPCC, Display Sleep (GPU0 GPIO 26 + SMPS5_A),
#      Camera Stage-1 & Flashlight (CAMP/VFE0/JPGE/FLSH/MMU1/MMU2 + DMPC;
#      uses op3_cam_stage1_pep_v2.asli removing HP MCLK1 TLMMGPIO 0x0E so OP3
#      FPC1020 1V8_EN GPIO 14 is never clobbered).
#   2. Wi-Fi QCA6174 v2 (PCI0/RP1 _S0W=0, G0D3=0/CMD3=0, PERST pulse, no L23 hang).
#   3. Cellular Modem PIL MPSS + RFS0 + IPA->BAMF + COEX + GPS/GNSS v2.
#   4. Simultaneous NFC PN548/NQ220 v2 + Capacitive Keys S1302 via SpbCx I2C8
#      (0x075B6000 single owner I2C8 serving both TCHP@0x20 & NFCD@0x28 @ 400 kHz).
#   5. Dual-Role USB OTG v2 (URS0 QCOM24B6, 0 PM02 GpioInt, _S0W=0,
#      3-device PEP0.LPCC for URS0/USB0/UFN0).
#   6. Dual Camera + Windows Camera AVStream v2 (IMX179 Front CAMF + IMX298
#      Rear CAMS + CAMP.INFO=0x01010300 + Dual PEP0.CPMX/CPXC ZERO LDO6_A +
#      op3_cam_avs0_v2.asli: Device (MMU5) 0x00D60000 CPP SMMU + GPU0.AVS0/CHDV
#      _DEP={MMU1,MMU5,VFE0} -> unlocks KSCATEGORY_VIDEO_CAMERA for BOTH cameras).
#   7. TSENS ThermalZone ACPI nodes OMITTED (OP3_TSENS_THERMAL=0 default:
#      persisted QCOM24AB..CF -> Service=qcpep causes Boot #2 bugcheck;
#      hardware TSENS IRQs remain intact inside PEP0._CRS).
#   8. Windows Hello Fingerprint Sensor FPNT (ACPI\OP3F1020, TLMM GPIO 14/86/95,
#      _DEP={GIO0,SCM0,TREE} for op3fpcwbdi.sys).
#
# Required user-supplied proprietary files under $PROPRIETARY_DIR (NOT in git):
#   $PROPRIETARY_DIR/elite-x3-uefi-nopatch.fd   (HP Elite x3 32-bit UEFI FD, 0x180000 B)
#   $PROPRIETARY_DIR/{mcfg,facp,facs,madt,gtdt,csrt}.acp   (HP Elite x3 PLAT/ACPI)
#   $PROPRIETARY_DIR/stock-dtb-section.bin      (OnePlus 3 stock appended DTB section)
#   $PROPRIETARY_DIR/stock-ramdisk.gz           (OnePlus 3 stock boot ramdisk)
#   $PROPRIETARY_DIR/aboot.img                  (OnePlus 3 stock aboot partition dump)
# Optional:
#   MKBOOTIMG_CMD="python3 /path/to/mkbootimg.py"
#   NTOSKRNL_PATH="/path/to/ntoskrnl.exe"       (if set, runs tools/emu_bcshow.py)
#
# Outputs TWO images sharing byte-identical DSDT & MCFG into $OUT_DIR:
#   A. trial_grand_master_v2_292s.img            (292 s timed PSCI reboot guard)
#   B. op3_w10m_grand_master_v2_unguarded.img    (unlimited interactive daily boot)

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
LAYERS="$SCRIPT_DIR/layers"
PROPRIETARY_DIR="${PROPRIETARY_DIR:-$REPO_ROOT/proprietary}"
OUT_DIR="${OUT_DIR:-$REPO_ROOT/out/grand_master_v2}"
OP3_TSENS_THERMAL="${OP3_TSENS_THERMAL:-0}"
WORK="/tmp/op3-grand-master-v2-build.$$"
trap 'rm -rf "$WORK"' EXIT

for req in elite-x3-uefi-nopatch.fd mcfg.acp facp.acp facs.acp madt.acp gtdt.acp csrt.acp stock-dtb-section.bin stock-ramdisk.gz aboot.img; do
    if [[ ! -f "$PROPRIETARY_DIR/$req" ]]; then
        echo "ERROR: Missing user-supplied proprietary file: $PROPRIETARY_DIR/$req" >&2
        echo "Set PROPRIETARY_DIR to a directory containing your own extracted HP Elite x3 / OP3 files." >&2
        exit 1
    fi
done

echo "=== [1/6] Verifying SHA-256 of ALL 27 upstream layer inputs & patches ==="
sha256sum -c - <<EOF
2a0c008c8373a8478173f84c30bb911e075e6691e4c46b2b6f8041bdb5a51445  $LAYERS/op3_hwn1.asli
3caa0407b56e9e8d2a09c048c0daf25cc0cf3f462cab7f959fe956a082dd7dad  $LAYERS/op3_bt_fix.patch
f8cb8ceb70fe27fecf623c3d73e8733c1d78151c7f42153fb1c261b919ce29df  $LAYERS/op3_bt_rev1_only.patch
421d1a2406dbb0d92ba4a0d51726730efdffd916fb82fe05480db9095f28ba25  $LAYERS/op3_audio_mbhc_op3.patch
37ce323da973337e671cc65b0a6fe3487067e436788be270ba310d9d7d6bfd01  $LAYERS/op3_dsdt_sensors.patch
6909337a53dae30b685e63d032f4d469a5630ff0440368ba2c1c3821a3fbd8d9  $LAYERS/op3_scss_sen1.asli
8d3caba2991fd3b38ab333e07b83743e908ef9362f15a23c25c7b524b0134926  $LAYERS/op3_scss_spcc.asli
5cdb455124f7756e17d7617067ef824a452bacc6e7eccb2a7db2771c42556c77  $LAYERS/op3_display_sleep_rails.patch
6ae1c030dfa8be79da8f498afe0e7953b8b1f82db6b2b68b828306cdf41fbed7  $LAYERS/op3_usb_urs0_otg.patch
8ebbc3687706ec1d2603ba3494ccbab251053bbea6bc2b2ce4fea454c5d2d605  $LAYERS/op3_cam_stage1.asli
1780b964e796f75775fc0c4920c6113434145fc9adf7d452234696f6d18cffb4  $LAYERS/op3_cam_stage1_pep_v2.asli
abab7231c040e1047680b088577f043acefd403cbb739e754024ac34b49fa001  $LAYERS/op3_wifi_pcie0_fix_v2.patch
e6d790baa18c05ef7503bfe78dc9cb7233529c572db8b40812cd0cda3a46bca6  $LAYERS/op3_modem_gps_v2.asli
3a247223025ba08d323a8e380f0d8c7839543eae16e898d2d71fe76a4a156247  $LAYERS/op3_modem_spcc.asli
dee2eb188a37f4796a72d9828c972daa14f371dd6804b63f5b1cbe12a60769df  $LAYERS/op3_modem_pep_scopes.asli
285f28d41e329230246ac9fef601a3aba78f265526874f1559cf5828934af153  $LAYERS/op3_nfc.asli
6f5c7d9dd4d5b971f44075556be1c56859ee640bce8676a0d089a0bec7497223  $LAYERS/op3_nfc_bsmd.asli
ad962825a1a09c5ea5363c7ffd19c439251785bd2f90904fce6ba5a44b141e8c  $LAYERS/op3_nfc_pep_scopes.asli
92b56d9ac692699da3fe0b03e95d785e2dbe5120a13b0a88b889bbc163095780  $LAYERS/op3_nfc_touchkey_coexist.patch
63831d0b7413d34e68638240e2b7a2f263bc53a2244d72d8448092c132de1c45  $LAYERS/op3_cam_imx179.asli
40513997ea40cb905d98b61d3946e3612d4336456f26a434b1a590f0aa47a52d  $LAYERS/op3_cam_imx298.asli
873191a6bac04a3412c601f37c30180b34bc4795dedbaf751075d9be189044ef  $LAYERS/op3_cam_avs0_v2.asli
d67436eee5779637cc04cc0ec7e8bd773c636ff8c928b4fb3d62c9b95facab75  $LAYERS/op3_cam_dual_pep.asli
2fbc8ecd4f01f31845fa6e5cd0e6f02cc3ffc065ff49d7137f11617d05392046  $LAYERS/op3_tsens_thermal.asli
af9b66df5bcd5b3aaca887e3d14a2f73e00790e8de96f26fed5e078cf3daf79b  $LAYERS/op3_fpnt_op3f1020.asli
0ae9a51b589150b2aa25bc99cf1d1413921b91248f567eff4c5a59e7da594997  $LAYERS/op3_grand_master_wire.patch
c8769b8e3af66f4af7e00826dfec780b8914ae0e3c0cdcb10e199027593e49e6  $LAYERS/op3_unguarded_notimeout.patch
EOF

echo "=== [2/6] Creating isolated build sandbox: $WORK ==="
rm -rf "$WORK"
mkdir -p "$WORK/native/bootshim32" "$WORK/native/out" \
         "$WORK/dtb" "$WORK/backup" "$WORK/w10m/ffu-extract/PLAT/ACPI" "$OUT_DIR"

ln -s "$PROPRIETARY_DIR/stock-dtb-section.bin"    "$WORK/dtb/stock-dtb-section.bin"
ln -s "$PROPRIETARY_DIR/stock-ramdisk.gz"         "$WORK/dtb/stock-ramdisk.gz"
ln -s "$PROPRIETARY_DIR/aboot.img"                "$WORK/backup/aboot.img"
for t in mcfg facp facs madt gtdt csrt; do
    ln -s "$PROPRIETARY_DIR/$t.acp" "$WORK/w10m/ffu-extract/PLAT/ACPI/$t.acp"
done
ln -s "$PROPRIETARY_DIR/elite-x3-uefi-nopatch.fd" "$WORK/native/out/elite-x3-uefi-nopatch.fd"
ln -s "$REPO_ROOT/boot/vec32"                     "$WORK/native/vec32"

for f in "$REPO_ROOT/boot/bootshim32"/*.{c,S,h,ld,asl,asli,sh}; do
    [[ -f "$f" ]] && cp "$f" "$WORK/native/bootshim32/"
done

# Materialize 512 B 8x8 ASCII bitmap font from plain-text con_font.hex
python3 - "$REPO_ROOT/boot/bootshim32/con_font.hex" "$WORK/native/bootshim32/con_font.bin" <<'PY'
import pathlib, sys
lines = [ln.strip() for ln in pathlib.Path(sys.argv[1]).read_text().splitlines() if ln.strip()]
raw = bytes.fromhex("".join(lines))
assert len(raw) == 512
pathlib.Path(sys.argv[2]).write_bytes(raw)
PY

chmod +x "$WORK/native/bootshim32"/*.sh

echo "=== [3/6] Applying ALL 8 Grand Master v2 layers (OP3_CAM_AVS0=1 + op3_cam_avs0_v2.asli, --fuzz=0) ==="
# Layer 1: Core
cp "$LAYERS/op3_hwn1.asli"              "$WORK/native/bootshim32/op3_hwn1.asli"
cp "$LAYERS/op3_scss_sen1.asli"         "$WORK/native/bootshim32/op3_scss_sen1.asli"
cp "$LAYERS/op3_scss_spcc.asli"         "$WORK/native/bootshim32/op3_scss_spcc.asli"
cp "$LAYERS/op3_cam_stage1.asli"        "$WORK/native/bootshim32/op3_cam_stage1.asli"
cp "$LAYERS/op3_cam_stage1_pep_v2.asli" "$WORK/native/bootshim32/op3_cam_stage1_pep.asli"

# Layer 3: Cellular Modem PIL MPSS + RFS0 + IPA->BAMF + COEX + GPS/GNSS v2
cp "$LAYERS/op3_modem_gps_v2.asli"      "$WORK/native/bootshim32/op3_modem_gps.asli"
cp "$LAYERS/op3_modem_spcc.asli"        "$WORK/native/bootshim32/op3_modem_spcc.asli"
cp "$LAYERS/op3_modem_pep_scopes.asli"  "$WORK/native/bootshim32/op3_modem_pep_scopes.asli"

# Layer 4: Simultaneous NFC PN548/NQ220 v2 + S1302 Capacitive Keys via SpbCx I2C8
cp "$LAYERS/op3_nfc.asli"               "$WORK/native/bootshim32/op3_nfc.asli"
cp "$LAYERS/op3_nfc_bsmd.asli"          "$WORK/native/bootshim32/op3_nfc_bsmd.asli"
cp "$LAYERS/op3_nfc_pep_scopes.asli"    "$WORK/native/bootshim32/op3_nfc_pep_scopes.asli"

# Layer 6: Dual Camera + AVS0 v2 (MMU5 CPP SMMU + GPU0.AVS0/CHDV _DEP={MMU1,MMU5,VFE0})
cp "$LAYERS/op3_cam_imx179.asli"        "$WORK/native/bootshim32/op3_cam_imx179.asli"
cp "$LAYERS/op3_cam_imx298.asli"        "$WORK/native/bootshim32/op3_cam_imx298.asli"
cp "$LAYERS/op3_cam_avs0_v2.asli"       "$WORK/native/bootshim32/op3_cam_avs0.asli"
cp "$LAYERS/op3_cam_dual_pep.asli"      "$WORK/native/bootshim32/op3_cam_dual_pep.asli"

# Layer 7: TSENS Thermal Zones (omitted by default via OP3_TSENS_THERMAL=0)
cp "$LAYERS/op3_tsens_thermal.asli"     "$WORK/native/bootshim32/op3_tsens_thermal.asli"

# Layer 8: Windows Hello Fingerprint Sensor FPNT (ACPI\OP3F1020)
cp "$LAYERS/op3_fpnt_op3f1020.asli"     "$WORK/native/bootshim32/op3_fpnt_op3f1020.asli"

cd "$WORK"
patch -p1 --fuzz=0 < "$LAYERS/op3_bt_fix.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_bt_rev1_only.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_audio_mbhc_op3.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_dsdt_sensors.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_display_sleep_rails.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_wifi_pcie0_fix_v2.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_nfc_touchkey_coexist.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_usb_urs0_otg.patch"

sha256sum -c - <<EOF
98339461266994d5ea9b825d4c339c47f2826e844b882a055f9a92f2c0ec5102  $WORK/native/bootshim32/op3_bt.asli
46296ac2af57130f954e9c739b7412bc5aa0dca0fb249cfaef5942da0168a9e2  $WORK/native/bootshim32/op3_audio.asli
ce2bc2c31934d9aa9ff838501c60c6c46a2abc89fe64672846318915f8a7cf4d  $WORK/native/bootshim32/op3_gpu0.asli
151ed7eb7d23e399811a6d3379e682caea6979203a52f0a0d682d88ce30eb91f  $WORK/native/bootshim32/op3_gpu_pep_scopes.asli
405d549c9c4b16d81ac4f5537609fa03e23cf52a03d583471f2016c6361e2a1d  $WORK/native/bootshim32/op3_usbfn.asli
31dc571646d253a95312d5eeb0174a6e74f283c41d26bf3f41d098cc7a1beace  $WORK/native/bootshim32/op3_usbfn_pep_scopes.asli
EOF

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

patch -p1 --fuzz=0 < "$LAYERS/op3_grand_master_wire.patch"
patch -p1 --fuzz=0 < "$LAYERS/op3_unguarded_notimeout.patch"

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

COMMON_ENV=(
    OP3_KERNEL_GUARD=1
    OP3_GUARD_RESERVED=1
    OP3_GUARD_PANEL_KICK=1
    OP3_GUARD_WIDE=1
    OP3_WINDOWS_ACPI=1
    OP3_WINDOWS_OP3_TIMER=1
    OP3_WINDOWS_ARCH_TIMER_ONLY=1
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
    OP3_PEP_3CPU=1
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
    OP3_TSENS_THERMAL="$OP3_TSENS_THERMAL"
    OP3_FPC_WBDI_ENABLE=1
    OP3_CI_DEV=1
    OP3_BUGCHECK_SHOW=1
    OP3_GUARD_QUIET_AFTER=3
    OP3_GOP_720P=1
)

echo "=== [4/6] Building Image A: 292s Guarded Grand Master v2 (trial_grand_master_v2_292s.img) ==="
cd "$WORK/native/bootshim32"
env "${COMMON_ENV[@]}" \
    OP3_WINDOWS_BOOT_GUARD_SECONDS=292 \
    OP3_GUARD_NO_TIMEOUT=0 \
    ./build_sec_ae0.sh 39b6 --windows-boot 2>&1 | tee "$OUT_DIR/build_grand_master_v2_292s.log" | tail -n 25

IMG_292=$(grep -oE "${WORK}/native/out/[^ ]+\.img" "$OUT_DIR/build_grand_master_v2_292s.log" | tail -n 1)
[[ -n "$IMG_292" && -f "$IMG_292" ]] || { echo "ERROR: missing built 292s v2 image" >&2; exit 1; }
VAR_292=$(basename "$IMG_292" -reloc.img)
ELF_292="$WORK/native/bootshim32/bootshim_sec_${VAR_292#oneplus3-w10m-32sec-}.elf"

cp "$IMG_292" "$OUT_DIR/trial_grand_master_v2_292s.img"
cp "$ELF_292" "$OUT_DIR/shim_grand_master_v2_292s.elf"
cp "$WORK/native/bootshim32/op3_minimal_dsdt.aml" "$OUT_DIR/dsdt_grand_master_v2.aml"

echo "=== [5/6] Building Image B: Unguarded Interactive Grand Master v2 (op3_w10m_grand_master_v2_unguarded.img) ==="
cd "$WORK/native/bootshim32"
env "${COMMON_ENV[@]}" \
    OP3_WINDOWS_BOOT_GUARD_SECONDS=0 \
    OP3_GUARD_NO_TIMEOUT=1 \
    ./build_sec_ae0.sh 39b6 --windows-boot 2>&1 | tee "$OUT_DIR/build_grand_master_v2_unguarded.log" | tail -n 25

IMG_UNG=$(grep -oE "${WORK}/native/out/[^ ]+\.img" "$OUT_DIR/build_grand_master_v2_unguarded.log" | tail -n 1)
[[ -n "$IMG_UNG" && -f "$IMG_UNG" ]] || { echo "ERROR: missing built unguarded v2 image" >&2; exit 1; }
VAR_UNG=$(basename "$IMG_UNG" -reloc.img)
ELF_UNG="$WORK/native/bootshim32/bootshim_sec_${VAR_UNG#oneplus3-w10m-32sec-}.elf"

cmp -s "$OUT_DIR/dsdt_grand_master_v2.aml" "$WORK/native/bootshim32/op3_minimal_dsdt.aml" \
    || { echo "ERROR: DSDT AML mismatch between 292s and unguarded v2 builds!" >&2; exit 1; }

cp "$IMG_UNG" "$OUT_DIR/op3_w10m_grand_master_v2_unguarded.img"
cp "$ELF_UNG" "$OUT_DIR/shim_grand_master_v2_unguarded.elf"

echo "=== [6/6] Disassembling DSDT v2 and emitting symbol maps ==="
cd "$OUT_DIR"
iasl -d dsdt_grand_master_v2.aml > disassembly_grand_master_v2.log 2>&1
llvm-nm -n --defined-only shim_grand_master_v2_292s.elf | awk 'NF==3' > symbols_grand_master_v2_292s.txt
llvm-nm -n --defined-only shim_grand_master_v2_unguarded.elf | awk 'NF==3' > symbols_grand_master_v2_unguarded.txt

if [[ -n "${NTOSKRNL_PATH:-}" && -f "${NTOSKRNL_PATH:-}" ]]; then
    python3 "$REPO_ROOT/tools/emu_bcshow.py" \
        "$OUT_DIR/shim_grand_master_v2_292s.elf" \
        "$OUT_DIR/symbols_grand_master_v2_292s.txt" \
        "$NTOSKRNL_PATH" | tee "$OUT_DIR/emulator_grand_master_v2_292s.txt"
    grep -q '^PASS' "$OUT_DIR/emulator_grand_master_v2_292s.txt"

    python3 "$REPO_ROOT/tools/emu_bcshow.py" \
        "$OUT_DIR/shim_grand_master_v2_unguarded.elf" \
        "$OUT_DIR/symbols_grand_master_v2_unguarded.txt" \
        "$NTOSKRNL_PATH" | tee "$OUT_DIR/emulator_grand_master_v2_unguarded.txt"
    grep -q '^PASS' "$OUT_DIR/emulator_grand_master_v2_unguarded.txt"
fi

sha256sum "$OUT_DIR/trial_grand_master_v2_292s.img" "$OUT_DIR/op3_w10m_grand_master_v2_unguarded.img" "$OUT_DIR/dsdt_grand_master_v2.aml"
echo "GRAND_MASTER_V2_BUILT_OK"
