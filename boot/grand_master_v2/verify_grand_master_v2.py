#!/usr/bin/env python3
"""verify_grand_master_v2.py — Exhaustive static, collision, acpiexec, ELF, and
Unicorn verification suite for the OnePlus 3 W10M Grand All-In-One Master v2
Images (all 8 layers + MMU5 CPP SMMU + GPU0.AVS0/CHDV; 292 s guarded + unguarded).
"""

import hashlib
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

REPO = pathlib.Path(os.environ.get("OP3_REPO_ROOT", str(pathlib.Path(__file__).resolve().parents[2])))
GM_V1 = REPO / "tmp_live_artifacts/op3_platform_20261213/grand_master_all"
OUT = REPO / "tmp_live_artifacts/op3_platform_20261213/grand_master_v2"

IMG_292 = OUT / "trial_grand_master_v2_292s.img"
IMG_UNG = OUT / "op3_w10m_grand_master_v2_unguarded.img"
ELF_292 = OUT / "shim_grand_master_v2_292s.elf"
ELF_UNG = OUT / "shim_grand_master_v2_unguarded.elf"
SYM_292 = OUT / "symbols_grand_master_v2_292s.txt"
SYM_UNG = OUT / "symbols_grand_master_v2_unguarded.txt"
AML_PATH = OUT / "dsdt_grand_master_v2.aml"
DSL_PATH = OUT / "dsdt_grand_master_v2.dsl"
LOG_292 = OUT / "build_grand_master_v2_292s.log"
LOG_UNG = OUT / "build_grand_master_v2_unguarded.log"
EMU_292 = OUT / "emulator_grand_master_v2_292s.txt"
EMU_UNG = OUT / "emulator_grand_master_v2_unguarded.txt"
BUILD_SH = OUT / "build_grand_master_v2.sh"
ACPIEXEC_LOG = OUT / "acpiexec_grand_master_v2.log"


def ok(msg: str) -> None:
    print(f"  [PASS] {msg}")


def fail(msg: str) -> None:
    print(f"  [FAIL] {msg}", file=sys.stderr)
    sys.exit(1)


def check(cond: bool, msg: str) -> None:
    if cond:
        ok(msg)
    else:
        fail(msg)


def check_repo_and_v1_clean() -> None:
    print("=== [Check 1/6] Shared repo & grand_master_all v1 untouched ===")
    expected_base = {
        "op3_minimal_dsdt.asl": "6d59495b2fc21b36d149584c3c196c72daa073b11a0320089895782a9b3a8b6f",
        "op3_qc_platform.asli": "121a38c693cbeaaa3830486ae4e5e81ecffc6bd294bee0e187626884f76ddfea",
        "op3_reset_guard.S": "d0352d14eccad1845a1132c1c17be95dae26c305c02d6426729089c8a60004ab",
        "build_sec_ae0.sh": "0de75b945bf9bda1b29b787f3510b6889f001f7b1eb329ff99ce9760c1806ac4",
        "op3_usbfn.asli": "e8df44716c3e2bba8d1cbc2dd02d5b1210dcdb8eecd5d18b887d77b7d324b048",
        "op3_wifi.asli": "d9cf28a62da9f86af3d5edc322ec2023bbde12cf6ab1a6d1631fefb66d7c5ea7",
        "op3_touch_device.asli": "29365b4e3bda15860bfd4878fbc82d4474927f759636401aa402b5f673f11368",
    }
    bs = REPO / "native/bootshim32"
    for fn, exp in expected_base.items():
        got = hashlib.sha256((bs / fn).read_bytes()).hexdigest()
        check(got == exp, f"Shared native/bootshim32/{fn} untouched ({got[:12]}...)")
    sandbox_only = [
        "op3_modem_gps.asli", "op3_nfc.asli", "op3_cam_stage1.asli",
        "op3_cam_imx179.asli", "op3_cam_imx298.asli", "op3_cam_avs0.asli",
        "op3_tsens_thermal.asli", "op3_fpnt_op3f1020.asli",
    ]
    leaked = [fn for fn in sandbox_only if (bs / fn).exists()]
    check(len(leaked) == 0, f"0 sandbox-only .asli files leaked into shared native/bootshim32/ ({leaked})")

    v1_sha = hashlib.sha256((GM_V1 / "SHA256SUMS.txt").read_bytes()).hexdigest()
    check(
        v1_sha == "6272b65a8747a8448b711d6ba3fed227f393feb5e884d0ae393ad37d2f2fa443",
        f"grand_master_all/ v1 SHA256SUMS.txt untouched ({v1_sha[:12]}...)",
    )


def check_aml_and_images() -> None:
    print("=== [Check 2/6] DSDT v2 AML, compile logs, and embedding in BOTH boot images ===")
    aml = AML_PATH.read_bytes()
    check(aml[:4] == b"DSDT", "dsdt_grand_master_v2.aml signature == DSDT")
    aml_len = struct.unpack_from("<I", aml, 4)[0]
    check(aml_len == len(aml), f"dsdt_grand_master_v2.aml length exact ({len(aml)} B)")
    check(sum(aml) % 256 == 0, "dsdt_grand_master_v2.aml ACPI checksum == 0")

    for name, logp in [("v2_292s", LOG_292), ("v2_unguarded", LOG_UNG)]:
        txt = logp.read_text(encoding="utf-8", errors="replace")
        check("0 Errors, 10 Warnings" in txt, f"{name} iasl compile: 0 Errors, 10 baseline Warnings")
        check("Warning  3046" not in txt and "Warning 3046" not in txt, f"{name} iasl compile: 0 Warning 3046")

    check(b"Display1Power1Info" in aml, "Display1Power1Info present inside GPU0._ROM raw AML buffer")
    dsl = DSL_PATH.read_text(encoding="utf-8")
    bth_m = re.search(r"Device \(BTH0\)(.*?)\n        Device \(", dsl, re.S)
    check(bth_m is not None and "UartSerialBusV2" in bth_m.group(1), "BTH0 uses UartSerialBusV2 (Rev=1)")

    for name, imgp in [("trial_grand_master_v2_292s.img", IMG_292), ("op3_w10m_grand_master_v2_unguarded.img", IMG_UNG)]:
        img = imgp.read_bytes()
        cnt = img.count(aml)
        check(cnt == 1, f"{name} embeds exact dsdt_grand_master_v2.aml verbatim (count={cnt})")
        mcfg_hits = []
        idx = 0
        while True:
            pos = img.find(b"MCFG", idx)
            if pos < 0:
                break
            if pos + 60 <= len(img):
                tlen = struct.unpack_from("<I", img, pos + 4)[0]
                if tlen == 60:
                    ecam_base = struct.unpack_from("<Q", img, pos + 44)[0]
                    seg, bus_start, bus_end = struct.unpack_from("<HBB", img, pos + 52)
                    if ecam_base == 0x0C000000 and seg == 0 and bus_start == 0 and bus_end == 1:
                        mcfg_hits.append(pos)
            idx = pos + 1
        check(len(mcfg_hits) == 1, f"{name} embeds valid 60 B MCFG (ECAM=0x0C000000, count={len(mcfg_hits)})")


def parse_devices_and_resources(dsl: str):
    """Parse Device(...) and ThermalZone(...) blocks with scope tracking."""
    raw_lines = dsl.splitlines()
    lines = [re.sub(r"//.*$", "", ln) for ln in raw_lines]
    scope_stack = []
    brace_depth = 0
    devices = {}
    hids = {}
    mmio = []
    irqs = []
    gpios = []

    cur_owner = "\\_SB"
    pending_header = None

    i = 0
    while i < len(lines):
        ln = lines[i]
        m_scope = re.match(r"^\s*Scope\s*\(([^)]+)\)", ln)
        m_dev = re.match(r"^\s*(Device|ThermalZone)\s*\(([^)]+)\)", ln)
        if m_scope:
            pending_header = ("Scope", m_scope.group(1).strip())
        elif m_dev:
            pending_header = (m_dev.group(1), m_dev.group(2).strip())

        opens = ln.count("{")
        closes = ln.count("}")
        if opens > 0 and pending_header is not None:
            kind, name = pending_header
            pending_header = None
            if kind == "Scope":
                full = name if name.startswith("\\") else "\\" + name
                full = full.replace("_SB_", "_SB")
            else:
                parent = scope_stack[-1][1] if scope_stack else "\\"
                full = f"{parent}.{name}" if parent != "\\" else f"\\{name}"
                devices.setdefault(full, []).append(i + 1)
            scope_stack.append((brace_depth + 1, full, kind))
            cur_owner = full

        brace_depth += opens - closes
        while scope_stack and brace_depth < scope_stack[-1][0]:
            scope_stack.pop()
        cur_owner = scope_stack[-1][1] if scope_stack else "\\"

        m_hid = re.search(r'Name\s*\(_HID,\s*"([^"]+)"\)', ln)
        if m_hid:
            hids[cur_owner] = m_hid.group(1)

        if re.search(r"\bMemory32Fixed\s*\(", ln):
            blk = " ".join(lines[i:i + 6])
            m = re.search(r"Memory32Fixed\s*\([^,]+,\s*(0x[0-9A-Fa-f]+)\s*,\s*(0x[0-9A-Fa-f]+)", blk)
            if m:
                base = int(m.group(1), 16)
                size = int(m.group(2), 16)
                if size > 0:
                    mmio.append((base, base + size, cur_owner))

        if re.search(r"\bInterrupt\s*\(", ln):
            blk = "\n".join(lines[i:i + 20])
            m = re.search(r"Interrupt\s*\([^)]*\)\s*\{([^}]*)\}", blk, re.S)
            if m:
                for hx in re.findall(r"0x[0-9A-Fa-f]+", m.group(1)):
                    irqs.append((int(hx, 16), cur_owner))

        m_gpio = re.search(r"\b(GpioIo|GpioInt)\s*\(", ln)
        if m_gpio:
            blk = "\n".join(lines[i:i + 12])
            m_ctl = re.search(r'"(\\\\[^"]+)"', blk)
            m_pins = re.search(r"\{([^}]*)\}", blk, re.S)
            if m_ctl and m_pins:
                ctl = m_ctl.group(1).replace("\\\\", "\\")
                for hx in re.findall(r"0x[0-9A-Fa-f]+", m_pins.group(1)):
                    gpios.append((ctl, int(hx, 16), cur_owner, m_gpio.group(1)))

        i += 1

    return devices, hids, mmio, irqs, gpios


def check_collisions_and_layers() -> None:
    print("=== [Check 3/6] Exhaustive collision, MMU5/AVS0 v2, and 8-layer safety audit ===")
    dsl = DSL_PATH.read_text(encoding="utf-8")
    devices, hids, mmio, irqs, gpios = parse_devices_and_resources(dsl)

    # 1. Duplicate Device/ThermalZone paths
    dups = {k: v for k, v in devices.items() if len(v) > 1}
    check(len(dups) == 0, f"0 duplicate Device/ThermalZone definitions (total={len(devices)}, dups={dups})")

    # 2. 8 distinct QCOM2400 MMUs including MMU5!
    mmus = sorted(d for d, h in hids.items() if h == "QCOM2400")
    check(len(mmus) == 8 and "\\_SB.MMU5" in mmus, f"8 distinct QCOM2400 MMUs incl. MMU5 ({mmus})")

    # 3. MMIO overlaps (non-vacuous!)
    check(len(mmio) >= 55, f"Parsed {len(mmio)} Memory32Fixed ranges (non-vacuous)")
    mmio_sorted = sorted(mmio)
    mmio_overlaps = []
    for a, b in zip(mmio_sorted, mmio_sorted[1:]):
        if a[1] > b[0] and a[2] != b[2]:
            mmio_overlaps.append((hex(a[0]), hex(a[1]), a[2], hex(b[0]), hex(b[1]), b[2]))
    check(len(mmio_overlaps) == 0, f"0 cross-device MMIO overlaps across {len(mmio)} Memory32Fixed ranges ({mmio_overlaps})")

    # 4. Cross-device IRQ overlaps
    irq_map = {}
    for g, owner in irqs:
        irq_map.setdefault(g, set()).add(owner)
    allowed_shared_irqs = {
        0xA3: {"\\_SB.URS0.USB0", "\\_SB.URS0.UFN0"},
        0xD4: {"\\_SB.URS0.USB0", "\\_SB.URS0.UFN0"},
        0x166: {"\\_SB.PM01", "\\_SB.PM02"},
    }
    bad_irqs = []
    for g, owners in sorted(irq_map.items()):
        if len(owners) > 1:
            if owners != allowed_shared_irqs.get(g):
                bad_irqs.append((hex(g), sorted(owners)))
    check(len(bad_irqs) == 0, f"0 unexpected cross-device IRQ overlaps across {len(irqs)} interrupts ({bad_irqs})")

    # 5. TLMM \_SB.GIO0 GPIO overlaps + GPIO 26 GPU0-only + FPNT 14/86/95
    tlmm_map = {}
    pm02_pins = []
    for ctl, pin, owner, kind in gpios:
        if ctl == "\\_SB.GIO0":
            tlmm_map.setdefault(pin, []).append((owner, kind))
        elif ctl == "\\_SB.PM02":
            pm02_pins.append((pin, owner, kind))
    check(len(tlmm_map) >= 15, f"Parsed {len(tlmm_map)} unique TLMM GIO0 pins (non-vacuous)")
    tlmm_overlaps = {p: o for p, o in tlmm_map.items() if len({x[0] for x in o}) > 1}
    check(len(tlmm_overlaps) == 0, f"0 cross-device TLMM GIO0 GPIO overlaps across {len(tlmm_map)} unique pins ({tlmm_overlaps})")
    check(
        tlmm_map.get(26) == [("\\_SB.GPU0", "GpioIo")],
        f"TLMM GPIO 26 strictly GPU0 (MON0 VDDI)-only ({tlmm_map.get(26)})",
    )
    check(
        tlmm_map.get(14) == [("\\_SB.FPNT", "GpioIo")]
        and tlmm_map.get(86) == [("\\_SB.FPNT", "GpioIo")]
        and tlmm_map.get(95) == [("\\_SB.FPNT", "GpioInt")],
        f"FPNT owns TLMM GPIO 14/86/95 exclusively ({tlmm_map.get(14)}, {tlmm_map.get(86)}, {tlmm_map.get(95)})",
    )

    # Run 137 #204/#206 GPIO 14 FPC1020 1V8_EN clobber guard: audit EVERY PEP TLMMGPIO pin!
    pep_tlmm_pins = set()
    for m in re.finditer(r'"TLMMGPIO",\s*Package\s*\([^)]*\)\s*\{\s*(0x[0-9A-Fa-f]+|Zero|One)', dsl):
        tok = m.group(1)
        pin = 0 if tok == "Zero" else (1 if tok == "One" else int(tok, 16))
        pep_tlmm_pins.add(pin)
    forbidden_pep_pins = {0, 1, 2, 3, 14, 26, 76, 86, 95, 132}
    clobbered = sorted(pep_tlmm_pins & forbidden_pep_pins)
    check(
        len(pep_tlmm_pins) >= 15 and len(clobbered) == 0,
        f"PEP TLMMGPIO audit ({len(pep_tlmm_pins)} pins): ZERO FPC1020(0..3/14/86/95)/Display(26)/TouchKey(76/132) clobbers ({clobbered})",
    )
    camp_pins_needed = {13, 15, 17, 18, 19, 20}
    check(
        camp_pins_needed.issubset(pep_tlmm_pins),
        f"OP3 camera MCLK0/MCLK2/CCI0/CCI1 PEP TLMMGPIO pins intact ({sorted(camp_pins_needed & pep_tlmm_pins)})",
    )

    # 6. All required devices (including MMU5 + GPU0.AVS0; NO TSENS ThermalZones per Run 136 #194/#195!)
    required_devs = [
        "\\_SB.HWN1", "\\_SB.BTH0", "\\_SB.ADSP.SLM1.ADCM.AUDD", "\\_SB.SCSS", "\\_SB.SEN1",
        "\\_SB.GPU0", "\\_SB.GPU0.MON0", "\\_SB.GPU0.AVS0",
        "\\_SB.CAMP", "\\_SB.VFE0", "\\_SB.JPGE", "\\_SB.FLSH",
        "\\_SB.MMU1", "\\_SB.MMU2", "\\_SB.MMU5",
        "\\_SB.PCI0", "\\_SB.PCI0.RP1",
        "\\_SB.AMSS", "\\_SB.RFS0", "\\_SB.IPA", "\\_SB.BAMF", "\\_SB.GPS", "\\_SB.COEX",
        "\\_SB.TCHP", "\\_SB.I2C8", "\\_SB.NFCD",
        "\\_SB.URS0", "\\_SB.URS0.USB0", "\\_SB.URS0.UFN0",
        "\\_SB.CAMS", "\\_SB.CAMF",
        "\\_SB.FPNT",
    ]
    missing = [d for d in required_devs if d not in devices]
    check(len(missing) == 0, f"All {len(required_devs)} required devices present (missing={missing})")

    # MMU5 + GPU0.AVS0/CHDV exact wiring checks
    mmu5_mmio = [(hex(a), hex(b - a)) for a, b, o in mmio if o == "\\_SB.MMU5"]
    mmu5_irqs = sorted(g for g, o in irqs if o == "\\_SB.MMU5")
    check(mmu5_mmio == [("0xd60000", "0xc000")], f"MMU5 MMIO == 0x00D60000/0xC000 ({mmu5_mmio})")
    check(mmu5_irqs == [0x127, 0x128, 0x12A], f"MMU5 IRQs == [0x127, 0x128, 0x12A] ({[hex(x) for x in mmu5_irqs]})")
    check("bf8f998b-7dd4-4d92-b3af-33f1f8ed3ef1" in dsl, "MMU5 GUID bf8f998b-7dd4-4d92-b3af-33f1f8ed3ef1 present")
    check('"QCOM_AVStream_8996"' in dsl and '"VEN_QCOM&DEV__AVSTREAM"' in dsl, "GPU0.CHDV declares QCOM_AVStream_8996")
    avs_m = re.search(r"Device \(AVS0\)(.*?)\n        Method \(CHDV", dsl, re.S)
    check(
        avs_m is not None and "MMU1" in avs_m.group(1) and "MMU5" in avs_m.group(1) and "VFE0" in avs_m.group(1),
        "GPU0.AVS0._DEP explicitly lists {MMU1, MMU5, VFE0}",
    )

    # URS0 v2 (0 PM02 ints + 3-device LPCC)
    urs0_pm02 = [p for p in pm02_pins if p[1] == "\\_SB.URS0"]
    check(len(urs0_pm02) == 0, f"URS0 v2 has 0 PM02 GpioInts ({urs0_pm02})")
    check('"QCOM2484"' not in dsl, "No standalone QCOM2484 (URS0 QCOM24B6 single DWC3 owner)")
    lpcc_m = re.search(r"Name \(LPCC,.*?\n        \}\)", dsl, re.S)
    check(
        lpcc_m is not None
        and '"\\\\_SB.URS0"' in lpcc_m.group(0)
        and '"\\\\_SB.URS0.USB0"' in lpcc_m.group(0)
        and '"\\\\_SB.URS0.UFN0"' in lpcc_m.group(0),
        "PEP0.LPCC has all 3 USB OTG devices (URS0, URS0.USB0, URS0.UFN0)",
    )

    # I2C8 single owner of 0x075B6000 serving TCHP@0x20 + NFCD@0x28
    qup2_owners = [owner for base, _, owner in mmio if base == 0x075B6000]
    check(qup2_owners == ["\\_SB.I2C8"], f"BLSP2 QUP2 0x075B6000 single owner == \\_SB.I2C8 ({qup2_owners})")
    tchp_m = re.search(r"Device \(TCHP\)(.*?)\n        Device \(", dsl, re.S)
    check(
        tchp_m is not None
        and "I2cSerialBusV2 (0x0020," in tchp_m.group(1)
        and "0x00061A80" in tchp_m.group(1)
        and '"\\\\_SB.I2C8"' in tchp_m.group(1)
        and "Name (_DEP," in tchp_m.group(1),
        "TCHP declares _DEP {I2C8} + I2cSerialBusV2(0x20 @ 400kHz on \\_SB.I2C8)",
    )
    nfcd_m = re.search(r"Device \(NFCD\)(.*?)\n        Device \(", dsl, re.S)
    check(
        nfcd_m is not None
        and "I2cSerialBusV2 (0x0028," in nfcd_m.group(1)
        and "0x00061A80" in nfcd_m.group(1)
        and '"\\\\_SB.I2C8"' in nfcd_m.group(1),
        "NFCD declares I2cSerialBusV2(0x28 @ 400kHz on \\_SB.I2C8)",
    )

    # Dual Camera + Rails + Thermal + Wi-Fi v2
    check("Return (0x01010300)" in dsl, "CAMP.INFO == 0x01010300 (Dual Camera CSID0/CCI0 + CSID1/CCI1)")
    cpxc_m = re.search(r"Name \(CPXC,.*?\n        \}\)", dsl, re.S)
    check(cpxc_m is not None and "LDO6_A" not in cpxc_m.group(0), "PEP0.CPXC has ZERO LDO6_A touchscreen rail")
    ldo31_cnt = dsl.count("PPP_RESOURCE_ID_LDO31_A")
    check(ldo31_cnt == 1, f"PPP_RESOURCE_ID_LDO31_A occurs exactly once (count={ldo31_cnt})")
    # Run 136/136E #194/#195 Boot #2 multi-boot safety: ZERO ThermalZone / QCOM24AB..CF nodes!
    tz_devs = sorted(d for d in devices if ".TZ" in d)
    check(len(tz_devs) == 0, f"Run 136 #194 catch: 0 ThermalZone (TZ*) nodes in DSDT ({tz_devs})")
    aml_bytes = AML_PATH.read_bytes()
    forbidden_tsens_hids = [
        "QCOM24AB", "QCOM24AC", "QCOM24AD", "QCOM24AE",
        "QCOM24AF", "QCOM24CC", "QCOM24CF",
        "QCOM24AA", "QCOM2491", "QCOM2493", "QCOM2490", "QCOM2486",
    ]
    found_tsens_dsl = [h for h in forbidden_tsens_hids if h in dsl]
    found_tsens_aml = [h for h in forbidden_tsens_hids if h.encode("ascii") in aml_bytes]
    check(
        len(found_tsens_dsl) == 0 and len(found_tsens_aml) == 0,
        f"Run 136 #194 catch: 0 QCOM24AB..CF / VADC thermal HIDs in DSL & AML ({found_tsens_dsl}, {found_tsens_aml})",
    )
    pci0_m = re.search(r"Device \(PCI0\)(.*?)\n        Device \(", dsl, re.S)
    check(
        pci0_m is not None
        and pci0_m.group(1).count("Name (_S0W, Zero)") >= 2
        and "Name (G0D3, Zero)" in dsl
        and "Name (CMD3, Zero)" in dsl
        and "PPSR = One" in dsl
        and "PASR = One" in dsl,
        "PCI0/RP1 Wi-Fi v2 _S0W=Zero (PCI0+RP1), Name(G0D3,Zero), Name(CMD3,Zero), PPSR/PASR present",
    )


def check_acpiexec() -> None:
    print("=== [Check 4/6] Exhaustive acpiexec -di -dt runtime evaluation (all devices, MMU5/AVS0/CHDV & 10 PEP scopes) ===")
    probe_asl = r'''
DefinitionBlock ("", "SSDT", 2, "OP3TST", "GM2PRB", 1)
{
    External (\_SB.PEP0.STND, MethodObj)
    External (\_SB.PEP0.G0MD, MethodObj)
    External (\_SB.PEP0.LPMD, MethodObj)
    External (\_SB.PEP0.CPMD, MethodObj)
    External (\_SB.PEP0.CPMX, MethodObj)
    External (\_SB.PEP0.IPMD, MethodObj)
    External (\_SB.PEP0.SPMD, MethodObj)
    External (\_SB.PEP0.BSMD, MethodObj)
    External (\_SB.PEP0.EWMD, MethodObj)
    External (\_SB.PEP0.RPMX, MethodObj)
    External (\_SB.CAMS._PS0, MethodObj)
    External (\_SB.CAMS._PS3, MethodObj)
    External (\_SB.CAMF._PS0, MethodObj)
    External (\_SB.CAMF._PS3, MethodObj)
    External (\_SB.NFCD._DSM, MethodObj)
    External (\_SB.URS0.UFN0._DSM, MethodObj)

    Method (TPEP, 0, Serialized)
    {
        Local0 = SizeOf (\_SB.PEP0.STND ())
        Local1 = SizeOf (\_SB.PEP0.G0MD ())
        Local2 = SizeOf (\_SB.PEP0.LPMD ())
        Local3 = SizeOf (\_SB.PEP0.CPMD ())
        Local4 = SizeOf (\_SB.PEP0.CPMX ())
        Local5 = SizeOf (\_SB.PEP0.IPMD ())
        Local6 = SizeOf (\_SB.PEP0.SPMD ())
        Local7 = SizeOf (\_SB.PEP0.BSMD ())
        If (LNotEqual (Local2, 3)) { Return (0xE002) }
        If (LNotEqual (Local4, 2)) { Return (0xE004) }
        If (LEqual (Local0, 0)) { Return (0xE000) }
        If (LEqual (Local1, 0)) { Return (0xE001) }
        If (LEqual (Local3, 0)) { Return (0xE003) }
        If (LEqual (Local5, 0)) { Return (0xE005) }
        If (LEqual (Local6, 0)) { Return (0xE006) }
        If (LEqual (Local7, 0)) { Return (0xE007) }
        If (LEqual (SizeOf (\_SB.PEP0.EWMD ()), 0)) { Return (0xE008) }
        If (LEqual (SizeOf (\_SB.PEP0.RPMX ()), 0)) { Return (0xE009) }
        Return (Local0)
    }

    Method (TCAM, 0, NotSerialized)
    {
        \_SB.CAMS._PS0 ()
        \_SB.CAMS._PS3 ()
        \_SB.CAMF._PS0 ()
        \_SB.CAMF._PS3 ()
        Return (0xCAFE)
    }

    Method (TNFC, 0, NotSerialized)
    {
        Local0 = \_SB.NFCD._DSM (ToUUID ("b615d26a-1567-4246-83f6-1522670671fb"), 0, 0, Package () {})
        Local1 = \_SB.NFCD._DSM (ToUUID ("b615d26a-1567-4246-83f6-1522670671fb"), 0, 2, Package () {})
        Local2 = \_SB.NFCD._DSM (ToUUID ("b615d26a-1567-4246-83f6-1522670671fb"), 0, 3, Package () {})
        Return (SizeOf (Local0))
    }

    Method (TUSB, 0, NotSerialized)
    {
        Local0 = \_SB.URS0.UFN0._DSM (ToUUID ("fe56cfeb-49d5-4378-a8a2-2978dbe54ad2"), 0, 0, Package () {})
        Local1 = \_SB.URS0.UFN0._DSM (ToUUID ("fe56cfeb-49d5-4378-a8a2-2978dbe54ad2"), 0, 1, Package () {})
        Return (Local1)
    }
}
'''
    with tempfile.TemporaryDirectory(prefix="gm2_acpiexec_") as td:
        td = pathlib.Path(td)
        pasl = td / "probe.asl"
        paml = td / "probe.aml"
        pasl.write_text(probe_asl, encoding="utf-8", newline="\n")
        subprocess.run(["iasl", "-p", str(td / "probe"), str(pasl)], check=True, capture_output=True)

        evals = [
            "\\TPEP", "\\TCAM", "\\TNFC", "\\TUSB",
            "\\_SB.PEP0.STND",
            # MMU5 + GPU0.AVS0 + CHDV + _DOD (NEW in Grand Master v2!)
            "\\_SB.MMU5._HID", "\\_SB.MMU5._UID", "\\_SB.MMU5._DEP", "\\_SB.MMU5._CRS",
            "\\_SB.MMU5.GUID", "\\_SB.MMU5.CTXI", "\\_SB.MMU5.OFFI", "\\_SB.MMU5.S2CB",
            "\\_SB.MMU5.HYPD", "\\_SB.MMU5.ARMV", "\\_SB.MMU5.CLCK",
            "\\_SB.GPU0._DOD", "\\_SB.GPU0.CHDV",
            "\\_SB.GPU0.AVS0._ADR", "\\_SB.GPU0.AVS0._CRS", "\\_SB.GPU0.AVS0._DEP",
            # Touch + NFC + I2C8
            "\\_SB.TCHP._STA", "\\_SB.TCHP._DEP", "\\_SB.TCHP._CRS",
            "\\_SB.I2C8._HID", "\\_SB.I2C8._UID", "\\_SB.I2C8._DEP", "\\_SB.I2C8._CRS",
            "\\_SB.NFCD._HID", "\\_SB.NFCD._UID", "\\_SB.NFCD._DEP", "\\_SB.NFCD._CRS",
            # USB OTG v2
            "\\_SB.URS0._HID", "\\_SB.URS0._DEP", "\\_SB.URS0._CRS",
            "\\_SB.URS0.USB0._S0W", "\\_SB.URS0.USB0._CRS", "\\_SB.URS0.USB0.PHYC",
            "\\_SB.URS0.UFN0._S0W", "\\_SB.URS0.UFN0._CRS", "\\_SB.URS0.UFN0.PHYC",
            # Dual Camera + Stage-1
            "\\_SB.CAMP._CRS", "\\_SB.CAMP.INFO",
            "\\_SB.FLSH._CRS", "\\_SB.VFE0._CRS", "\\_SB.JPGE._CRS",
            "\\_SB.MMU1._CRS", "\\_SB.MMU2._CRS",
            "\\_SB.CAMS._HID", "\\_SB.CAMS._UID", "\\_SB.CAMS._DEP", "\\_SB.CAMS._CRS", "\\_SB.CAMS._S1D",
            "\\_SB.CAMF._HID", "\\_SB.CAMF._UID", "\\_SB.CAMF._DEP", "\\_SB.CAMF._CRS", "\\_SB.CAMF._S1D",
            # Modem + GPS + COEX
            "\\_SB.RMTB", "\\_SB.RMTX", "\\_SB.PILC.ACPO",
            "\\_SB.RFS0._CRS", "\\_SB.AMSS._STA", "\\_SB.AMSS._CRS",
            "\\_SB.AMSS.CHLD", "\\_SB.AMSS.RPEC", "\\_SB.AMSS.SDCI", "\\_SB.AMSS.SHUT", "\\_SB.AMSS.SSRE", "\\_SB.AMSS.VLMT",
            "\\_SB.IPA._DEP", "\\_SB.IPA._CRS", "\\_SB.IPA.IPAP", "\\_SB.IPA.TSER",
            "\\_SB.BAMF._DEP", "\\_SB.BAMF._CRS", "\\_SB.GPS._HID", "\\_SB.COEX._HID",
            # Wi-Fi v2 + GPU + BT + HWN1 + SCSS
            "\\_SB.G0D3", "\\_SB.CMD3",
            "\\_SB.PCI0._CRS", "\\_SB.PCI0._S0W", "\\_SB.PCI0.RP1._S0W",
            "\\_SB.GPU0._CRS", "\\_SB.GPU0.MON0._ADR",
            "\\_SB.BTH0._CRS", "\\_SB.HWN1._CRS", "\\_SB.SCSS._CRS",
            # Windows Hello FPNT
            "\\_SB.FPNT._HID", "\\_SB.FPNT._UID", "\\_SB.FPNT._STA", "\\_SB.FPNT._DEP", "\\_SB.FPNT._CRS",
        ]
        cmd_text = "\n".join(f"evaluate {e}" for e in evals) + "\nquit\n"
        res = subprocess.run(
            ["acpiexec", "-di", "-dt", str(AML_PATH), str(paml)],
            input=cmd_text,
            capture_output=True,
            text=True,
        )
        out_txt = res.stdout + ("\n" + res.stderr if res.stderr else "")
        ACPIEXEC_LOG.write_text(out_txt, encoding="utf-8", newline="\n")
        check(res.returncode == 0, f"acpiexec -di -dt exited 0 (rc={res.returncode})")
        check("ACPI Error" not in out_txt, f"acpiexec -di -dt ({len(evals)} evals): 0 ACPI Error")
        ae_hits = re.findall(r"\bAE_[A-Z0-9_]+\b", out_txt)
        check(len(ae_hits) == 0, f"acpiexec -di -dt: 0 AE_* exceptions ({ae_hits})")
        check("0000000000000014" in out_txt, "\\TPEP passed all 10 PEP scopes (STND count == 20 / 0x14)")
        check("000000000000CAFE" in out_txt, "\\TCAM CAMS/CAMF _PS0/_PS3 passed (0xCAFE)")
        check("0000000000000020" in out_txt, "\\TUSB UFN0._DSM(1) == 0x20")
        check("0000000000024321" in out_txt and '"QCOM_AVStream_8996"' in out_txt, "GPU0._DOD/AVS0._ADR=0x24321 & GPU0.CHDV='QCOM_AVStream_8996' evaluated OK")
        check("Name MMU5 Device" in out_txt and "02 05 04 05 04" in out_txt, "MMU5 device ref in AVS0._DEP & MMU5.CTXI == 02 05 04 05 04 evaluated OK")
        check("0000000001010300" in out_txt, "CAMP.INFO evaluated == 0x01010300")
        check("0000000085E00000" in out_txt and "0000000000200000" in out_txt, "RMTB=0x85E00000, RMTX=0x00200000")
        check('"OP3F1020"' in out_txt, 'FPNT._HID evaluated == "OP3F1020"')


def load_syms(path: pathlib.Path) -> dict:
    syms = {}
    for ln in path.read_text(encoding="utf-8").splitlines():
        parts = ln.split()
        if len(parts) == 3:
            syms[parts[2]] = int(parts[0], 16)
    return syms


def check_guard_elfs_and_unicorn() -> None:
    print("=== [Check 5/6] Guard 292s & Unguarded v2 ELF disassembly + Unicorn simulation ===")
    s292 = load_syms(SYM_292)
    sung = load_syms(SYM_UNG)

    for tag, syms, emu_txt in [("v2_292s", s292, EMU_292), ("v2_unguarded", sung, EMU_UNG)]:
        blob_len = syms["op3_reset_guard_blob_end"] - syms["op3_reset_guard_secondary"]
        check(0 < blob_len <= 4096, f"{tag} guard blob fits in 1 page ({blob_len} B <= 4096 B)")
        check("op3_ci_dev_prepare" in syms, f"{tag} ELF includes op3_ci_dev_prepare (OP3_CI_DEV=1)")
        check("op3_bc_prepare" in syms, f"{tag} ELF includes op3_bc_prepare (OP3_BUGCHECK_SHOW=1)")
        et = emu_txt.read_text(encoding="utf-8")
        check(et.strip().splitlines()[-1] == "PASS", f"{tag} tools/emu_bcshow.py == PASS")

    d292 = (OUT / "guard_disasm_v2_292s.txt").read_text(encoding="utf-8")
    check("mov\tr0, #292" in d292 and "<op3_reset_guard_start>" in d292, "v2 292s ELF calls op3_reset_guard_start(292)")

    dung = (OUT / "guard_disasm_v2_unguarded.txt").read_text(encoding="utf-8")
    check("mov\tr0, #0" in dung and "<op3_reset_guard_start>" in dung, "v2 unguarded ELF calls op3_reset_guard_start(0)")
    check(
        re.search(r"b\s+0x[0-9a-f]+\s+<op3_reset_guard_counter_poll>.*\n\s*\n?[0-9a-f]+\s+<op3_reset_guard_reset>:", dung) is not None,
        "v2 unguarded ELF poll loop ends with unconditional `b <op3_reset_guard_counter_poll>` (op3_reset_guard_reset unreachable)",
    )
    check("cmp\tr0, r3" not in dung, "v2 unguarded ELF has ZERO `cmp r0, r3` timeout branch")
    check("cmp\tr8, #0" in dung and "movhs\tr8, #1" in dung, "v2 unguarded ELF has sticky r8 quiet latch (immune to 15.9 h wrap)")

    wrap_code = r'''
import struct, sys
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ_UNMAPPED, UC_HOOK_MEM_WRITE_UNMAPPED
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_R4, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R8,
    UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
)
elf_path, sym_path = sys.argv[1], sys.argv[2]
syms = {}
for ln in open(sym_path):
    p = ln.split()
    if len(p) == 3:
        syms[p[2]] = int(p[0], 16)
elf = open(elf_path, "rb").read()
phoff, = struct.unpack_from("<I", elf, 0x1C)
phentsize, phnum = struct.unpack_from("<HH", elf, 0x2A)
mu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
for i in range(phnum):
    t, off, va, pa, fsz, msz = struct.unpack_from("<6I", elf, phoff + i * phentsize)
    if t != 1 or msz == 0:
        continue
    lo, hi = va & ~0xFFF, (va + msz + 0xFFF) & ~0xFFF
    try:
        mu.mem_map(lo, hi - lo)
    except Exception:
        pass
    mu.mem_write(va, elf[off:off + fsz])
GUARD = 0x9F000000
blob_len = syms["op3_reset_guard_blob_end"] - syms["op3_reset_guard_secondary"]
mu.mem_map(GUARD, 0x1000)
mu.mem_write(GUARD, bytes(mu.mem_read(syms["op3_reset_guard_secondary"], blob_len)))
poll_va = GUARD + syms["op3_reset_guard_counter_poll"] - syms["op3_reset_guard_secondary"]
reset_va = GUARD + syms["op3_reset_guard_system_reset"] - syms["op3_reset_guard_secondary"]
mu.mem_write(poll_va, struct.pack("<I", 0xE320F000))
mmio_faults = []
mu.hook_add(UC_HOOK_MEM_READ_UNMAPPED | UC_HOOK_MEM_WRITE_UNMAPPED,
            lambda uc, acc, a, sz, v, d: mmio_faults.append(hex(a)) or False)
hit_reset = []
poll_hits = [0]
def code_hook(uc, addr, sz, _):
    if addr == reset_va:
        hit_reset.append(addr)
        uc.emu_stop()
    elif addr == poll_va:
        poll_hits[0] += 1
        if poll_hits[0] >= 5:
            uc.emu_stop()
mu.hook_add(UC_HOOK_CODE, code_hook)
mu.reg_write(UC_ARM_REG_R0, 100)
mu.reg_write(UC_ARM_REG_R1, 0x100)
mu.reg_write(UC_ARM_REG_R2, 0)
mu.reg_write(UC_ARM_REG_R3, 0)
mu.reg_write(UC_ARM_REG_R4, 0)
mu.reg_write(UC_ARM_REG_R6, 0x00901014)
mu.reg_write(UC_ARM_REG_R7, 0x0090201C)
mu.reg_write(UC_ARM_REG_R8, 1)
mu.reg_write(UC_ARM_REG_R9, 2343)
mu.reg_write(UC_ARM_REG_R10, 0)
mu.reg_write(UC_ARM_REG_R11, 0)
mu.emu_start(poll_va, 0, count=500)
assert poll_hits[0] >= 5 and len(hit_reset) == 0 and len(mmio_faults) == 0, (poll_hits[0], hit_reset, mmio_faults)
print(f"WRAP_PROOF_OK loops={poll_hits[0]} resets=0 mmio_faults=0")
'''
    with tempfile.NamedTemporaryFile("w", suffix=".py", dir=str(OUT), delete=False) as tf:
        tf.write(wrap_code)
        tmp_py = pathlib.Path(tf.name)
    try:
        try:
            import unicorn  # noqa: F401
            wres = subprocess.run(["python3", str(tmp_py), str(ELF_UNG), str(SYM_UNG)], capture_output=True, text=True, check=True)
        except ImportError:
            win_py = subprocess.check_output(["wslpath", "-w", str(tmp_py)], text=True).strip()
            win_elf = subprocess.check_output(["wslpath", "-w", str(ELF_UNG)], text=True).strip()
            win_sym = subprocess.check_output(["wslpath", "-w", str(SYM_UNG)], text=True).strip()
            wres = subprocess.run(["python.exe", win_py, win_elf, win_sym], capture_output=True, text=True, check=True)
        check("WRAP_PROOF_OK" in wres.stdout, f"Unicorn post-15.9h wrap proof: {wres.stdout.strip()}")
    finally:
        tmp_py.unlink(missing_ok=True)


def check_script_hygiene() -> None:
    print("=== [Check 6/6] Script hygiene ===")
    raw = BUILD_SH.read_bytes()
    check(b"\r" not in raw, "build_grand_master_v2.sh is pure LF (0 CR bytes)")
    subprocess.run(["bash", "-n", str(BUILD_SH)], check=True)
    ok("build_grand_master_v2.sh passes bash -n")


def main() -> None:
    check_repo_and_v1_clean()
    check_aml_and_images()
    check_collisions_and_layers()
    check_acpiexec()
    check_guard_elfs_and_unicorn()
    check_script_hygiene()
    print("\nALL_GRAND_MASTER_V2_VERIFICATIONS_PASSED")


if __name__ == "__main__":
    main()
