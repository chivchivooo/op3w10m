#!/usr/bin/env python3
"""
stage_op3fpcwbdi_hive.py — Offline SYSTEM hive patcher & verifier for op3fpcwbdi.sys
(OnePlus 3 W10M Stage-1 / Stage-2 Windows Hello WBDI & QcTrEE FPC1020 Driver).

Modes:
  --mode stage2 (DEFAULT):
      Configures WinBio\Configurations\0 identically to stock HP Elite x3 fpc_wbdi_um_spi.inf:
        SensorMode           = 2 (WINBIO_SENSOR_ADVANCED_MODE)
        SystemSensor         = 1
        DatabaseId           = "DB192749-088D-2130-03F0-E6129F1E2BEA"
        SensorAdapterBinary  = "FpcSensorAdapter.dll"     (WHQL-signed, stock HP MainOS)
        EngineAdapterBinary  = "FpcEngineAdapter.dll"     (WHQL-signed, stock HP MainOS)
        StorageAdapterBinary = "WinBioStorageAdapter.DLL" (WHQL-signed, stock HP MainOS)
  --mode stage1:
      Fallback basic-mode probe config (SensorMode=1, WinBioSensorAdapter.dll).

Device Binding:
  --acpi-only (RECOMMENDED for Grand Master v1/v2 DSDTs with Device FPNT / _HID="OP3F1020"):
      Registers ControlSet001\Services\op3fpcwbdi AND binds ControlSet001\Enum\ACPI\OP3F1020\0
      (Service="op3fpcwbdi", ClassGUID=Biometric, ConfigFlags=0, Device Parameters\WinBio\...)
      while preserving existing ACPI\OP3F1020\0 LogConf/Properties; does NOT create ROOT\OP3FPC.
  Default (no --acpi-only; zero-DSDT-change builds without FPNT):
      Registers ControlSet001\Services\op3fpcwbdi AND ControlSet001\Enum\ROOT\OP3FPC\0000
      with Device Parameters\WinBio\Configurations\0.

Usage:
  python stage_op3fpcwbdi_hive.py patch  [--mode stage2|stage1] [--acpi-only] <in_SYSTEM> <out_SYSTEM>
  python stage_op3fpcwbdi_hive.py verify [--mode stage2|stage1] [--acpi-only] <SYSTEM>
"""
import hashlib
import shutil
import struct
import sys
from pathlib import Path

HIVE_TOOLS = Path(__import__("os").environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
if str(HIVE_TOOLS) not in sys.path:
    sys.path.insert(0, str(HIVE_TOOLS))

from hivedit import BASE, Hive, REG_DWORD, REG_SZ  # noqa: E402
from Registry import Registry  # noqa: E402

REG_EXPAND_SZ = 2
REG_BINARY = 3
REG_MULTI_SZ = 7
BS = chr(92)

BIOMETRIC_CLASS_GUID = "{53d29ef7-377c-4d14-864b-eb3a85769359}"
CONTAINER_ID_ROOT = "{00000000-0000-0000-ffff-ffffffffffff}"
FP_DATABASE_ID = "DB192749-088D-2130-03F0-E6129F1E2BEA"
IMAGE_PATH = r"\SystemRoot\System32\Drivers\op3fpcwbdi.sys"
DISPLAY_NAME = "OnePlus 3 FPC1020 WBDI Fingerprint Driver"
DEVICE_DESC = "OnePlus 3 FPC1020 Fingerprint Sensor"
# Exact 72-byte self-relative SD D:P(A;;GA;;;BA)(A;;GA;;;SY) from stock HP
# DriverDatabase\DriverPackages\fpc_wbdi_um_spi.inf_arm_7dcf6740b39334e3\
# Configurations\FpcSpb_Install_T.NT\Properties\{a45c254e-df1c-4efd-8020-67d146a850e0}\0019
BIOMETRIC_SECURITY_SD = bytes.fromhex(
    "0100049000000000000000000000000014000000020034000200000000001800"
    "0000001001020000000000052000000020020000000014000000001001010000"
    "0000000512000000"
)

ACPI_HWIDS = [r"ACPI\VEN_OP3F&DEV_1020", r"ACPI\OP3F1020", "*OP3F1020"]
ROOT_HWIDS = [r"ROOT\OP3FPC"]


class GrowableHive(Hive):
    """Subclass of hivedit.Hive that reuses free cells first and cleanly appends
    standard 4096-byte regf 1.x hbins only if existing free space is exhausted."""

    def alloc(self, n):
        need = (n + 4 + 7) & ~7
        for off, sz in self.free_cells():
            if sz >= need:
                if sz - need >= 16:
                    struct.pack_into("<i", self.d, BASE + off + need, sz - need)
                else:
                    need = sz
                struct.pack_into("<i", self.d, BASE + off, -need)
                self.d[BASE + off + 4:BASE + off + need] = bytes(need - 4)
                return off
        size = (need + 0x20 + 0xFFF) & ~0xFFF
        o = BASE + self.binslen
        if o + size > len(self.d):
            self.d.extend(bytes(o + size - len(self.d)))
        self.d[o:o + size] = bytes(size)
        self.d[o:o + 4] = b"hbin"
        struct.pack_into("<II", self.d, o + 4, self.binslen, size)
        struct.pack_into("<i", self.d, o + 0x20, size - 0x20)
        self.binslen += size
        struct.pack_into("<I", self.d, 0x28, self.binslen)
        return self.alloc(n)


def ensure_key(h: Hive, key_path: str):
    nk = h.root
    for part in key_path.split(BS):
        c = h.child(nk, part)
        nk = c if c is not None else h.add_key(nk, part)
    return nk


def reg_dword(v: int):
    return REG_DWORD, struct.pack("<I", v)


def reg_sz(v: str):
    return REG_SZ, (v + "\0").encode("utf-16le")


def reg_expand_sz(v: str):
    return REG_EXPAND_SZ, (v + "\0").encode("utf-16le")


def reg_multi_sz(items):
    raw = "".join(s + "\0" for s in items) + "\0"
    return REG_MULTI_SZ, raw.encode("utf-16le")


def mode_winbio_cfg(mode: str):
    if mode == "stage2":
        return 2, "FpcSensorAdapter.dll", "FpcEngineAdapter.dll", "WinBioStorageAdapter.DLL"
    if mode == "stage1":
        return 1, "WinBioSensorAdapter.dll", "FpcEngineAdapter.dll", "WinBioStorageAdapter.DLL"
    raise ValueError(f"Unsupported mode: {mode}")


def verify_regf_and_hbins(hive_path: Path):
    data = hive_path.read_bytes()
    assert len(data) >= 8192 and (len(data) & 0xFFF) == 0, f"Unaligned hive size {len(data)}"
    assert data[:4] == b"regf", f"{hive_path}: bad regf magic {data[:4]!r}"
    seq1, seq2 = struct.unpack_from("<II", data, 4)
    assert seq1 == seq2, f"{hive_path}: dirty hive seq1={seq1} != seq2={seq2}"
    binslen = struct.unpack_from("<I", data, 0x28)[0]
    assert (binslen & 0xFFF) == 0 and BASE + binslen <= len(data), f"Bad binslen=0x{binslen:x} for len=0x{len(data):x}"

    stored_csum = struct.unpack_from("<I", data, 508)[0]
    x = 0
    for i in range(0, 508, 4):
        x ^= struct.unpack_from("<I", data, i)[0]
    if x == 0xFFFFFFFF:
        x = 0xFFFFFFFE
    elif x == 0:
        x = 1
    assert stored_csum == x, f"{hive_path}: regf checksum mismatch stored=0x{stored_csum:08x} calc=0x{x:08x}"

    pos = BASE
    hbin_count = 0
    while pos < BASE + binslen:
        assert data[pos:pos + 4] == b"hbin", f"Corrupt hbin magic at 0x{pos:x}"
        hbin_off, hbin_sz = struct.unpack_from("<II", data, pos + 4)
        assert hbin_off == pos - BASE, f"hbin offset mismatch at 0x{pos:x}: got 0x{hbin_off:x}"
        assert hbin_sz >= 0x1000 and (hbin_sz & 0xFFF) == 0, f"Bad hbin size 0x{hbin_sz:x} at 0x{pos:x}"
        c = pos + 0x20
        while c < pos + hbin_sz:
            csz = struct.unpack_from("<i", data, c)[0]
            assert csz != 0 and (abs(csz) & 7) == 0, f"Corrupt cell size {csz} at 0x{c:x}"
            c += abs(csz)
        assert c == pos + hbin_sz, f"Cell walk overshot hbin at 0x{pos:x}: end=0x{c:x} vs 0x{pos+hbin_sz:x}"
        pos += hbin_sz
        hbin_count += 1
    assert pos == BASE + binslen, f"hbin walk ended at 0x{pos:x} != 0x{BASE+binslen:x}"
    return seq1, stored_csum, binslen, hbin_count


def verify_hive(hive_path: Path, acpi_only: bool = False, mode: str = "stage2"):
    seq, csum, binslen, hbin_cnt = verify_regf_and_hbins(hive_path)
    reg = Registry.Registry(str(hive_path))
    exp_smode, exp_sensor_dll, exp_engine_dll, exp_storage_dll = mode_winbio_cfg(mode)

    svc = reg.open(r"ControlSet001\Services\op3fpcwbdi")
    assert svc.value("Type").value() == 1
    assert svc.value("Start").value() == 3
    assert svc.value("ErrorControl").value() == 1
    assert svc.value("ImagePath").value() == IMAGE_PATH
    assert svc.value("ImagePath").value_type() == REG_EXPAND_SZ
    assert svc.value("DisplayName").value() == DISPLAY_NAME

    if acpi_only:
        dev_rel = r"ControlSet001\Enum\ACPI\OP3F1020\0"
        exp_hwids = ACPI_HWIDS
        exp_caps = 48
    else:
        dev_rel = r"ControlSet001\Enum\ROOT\OP3FPC\0000"
        exp_hwids = ROOT_HWIDS
        exp_caps = 0

    en = reg.open(dev_rel)
    hwids = [s for s in en.value("HardwareID").value() if s]
    assert hwids == exp_hwids, f"Unexpected HardwareID at {dev_rel}: {hwids}"
    assert en.value("HardwareID").value_type() == REG_MULTI_SZ
    assert en.value("Service").value() == "op3fpcwbdi"
    assert en.value("Class").value() == "Biometric"
    assert en.value("ClassGUID").value() == BIOMETRIC_CLASS_GUID
    assert en.value("ConfigFlags").value() == 0
    assert en.value("Capabilities").value() == exp_caps
    assert en.value("DeviceCharacteristics").value() == 0x100
    assert en.value("Exclusive").value() == 1
    assert en.value("Security").value_type() == REG_BINARY
    assert en.value("Security").value() == BIOMETRIC_SECURITY_SD
    assert en.value("DeviceDesc").value() == DEVICE_DESC
    assert en.value("Mfg").value() == "OnePlus"
    assert en.value("ContainerID").value().lower() == CONTAINER_ID_ROOT.lower()

    cfgs = reg.open(dev_rel + r"\Device Parameters\WinBio\Configurations")
    assert cfgs.value("DefaultConfiguration").value() == "0"
    c0 = reg.open(dev_rel + r"\Device Parameters\WinBio\Configurations\0")
    assert c0.value("DatabaseId").value() == FP_DATABASE_ID
    assert c0.value("SensorMode").value() == exp_smode
    assert c0.value("SystemSensor").value() == 1
    assert c0.value("SensorAdapterBinary").value() == exp_sensor_dll
    assert c0.value("EngineAdapterBinary").value() == exp_engine_dll
    assert c0.value("StorageAdapterBinary").value() == exp_storage_dll

    # Regression checks: ensure critical OP3 + Biometric + QcTrEE + Modem services remain intact
    cls = reg.open(rf"ControlSet001\Control\Class\{BIOMETRIC_CLASS_GUID}")
    assert cls.value("Class").value() == "Biometric"
    assert reg.open(r"ControlSet001\Services\WbioSrvc").value("Start").value() == 2
    assert reg.open(r"ControlSet001\Services\op3touch").value("Start").value() == 3
    assert reg.open(r"ControlSet001\Services\op3batt").value("Start").value() == 3
    qctree_fp = reg.open(
        r"ControlSet001\Services\QcTrEE\Parameters\SecureServices\{2A51AA84-2DFF-468C-9629-B50103B969D9}"
    )
    assert str(qctree_fp.value("FileName").value()).lower() == "fpctzapp.mbn"
    assert qctree_fp.value("Enabled").value() == 1
    assert qctree_fp.value("LoadApp").value() == 1
    assert reg.open(r"ControlSet001\Services\QCREMOTEFS").value("FileBased").value() == 1

    sha = hashlib.sha256(hive_path.read_bytes()).hexdigest()
    print(
        f"[PASS] Verified {hive_path} (mode={mode}, acpi_only={acpi_only}, dev={dev_rel}): "
        f"regf seq={seq} csum=0x{csum:08x} size={hive_path.stat().st_size} "
        f"binslen={binslen} hbins={hbin_cnt} sha256={sha}"
    )
    return True


def patch_hive(in_path: Path, out_path: Path, acpi_only: bool = False, mode: str = "stage2"):
    assert in_path.is_file(), f"Missing input hive: {in_path}"
    in_seq, _, _, _ = verify_regf_and_hbins(in_path)
    orig_size = in_path.stat().st_size
    smode, sensor_dll, engine_dll, storage_dll = mode_winbio_cfg(mode)

    if in_path.resolve() != out_path.resolve():
        shutil.copy2(in_path, out_path)

    h = GrowableHive(str(out_path))
    svc = ensure_key(h, BS.join(["ControlSet001", "Services", "op3fpcwbdi"]))
    h.set_value(svc, "Type", *reg_dword(1))
    h.set_value(svc, "Start", *reg_dword(3))
    h.set_value(svc, "ErrorControl", *reg_dword(1))
    h.set_value(svc, "ImagePath", *reg_expand_sz(IMAGE_PATH))
    h.set_value(svc, "DisplayName", *reg_sz(DISPLAY_NAME))

    if acpi_only:
        dev_parts = ["ControlSet001", "Enum", "ACPI", "OP3F1020", "0"]
        hwids = ACPI_HWIDS
        caps = 48
    else:
        dev_parts = ["ControlSet001", "Enum", "ROOT", "OP3FPC", "0000"]
        hwids = ROOT_HWIDS
        caps = 0

    en = ensure_key(h, BS.join(dev_parts))
    h.set_value(en, "HardwareID", *reg_multi_sz(hwids))
    h.set_value(en, "Service", *reg_sz("op3fpcwbdi"))
    h.set_value(en, "Class", *reg_sz("Biometric"))
    h.set_value(en, "ClassGUID", *reg_sz(BIOMETRIC_CLASS_GUID))
    h.set_value(en, "ConfigFlags", *reg_dword(0))
    h.set_value(en, "Capabilities", *reg_dword(caps))
    h.set_value(en, "DeviceCharacteristics", *reg_dword(0x100))
    # Required by wbiosrvc.dll!0x1002612e..0x1002614c (DevObjGetDeviceRegistryProperty
    # SPDRP_EXCLUSIVE=0x1A -> rejects sensor with 0x800703F3 / Event 1110 if 0!)
    h.set_value(en, "Exclusive", *reg_dword(1))
    # Direct PnP SPDRP_SECURITY translation of HP FpcSpb DEVPKEY_Device_Security (0019)
    h.set_value(en, "Security", REG_BINARY, BIOMETRIC_SECURITY_SD)
    h.set_value(en, "DeviceDesc", *reg_sz(DEVICE_DESC))
    h.set_value(en, "Mfg", *reg_sz("OnePlus"))
    h.set_value(en, "ContainerID", *reg_sz(CONTAINER_ID_ROOT))

    cfgs = ensure_key(h, BS.join(dev_parts + ["Device Parameters", "WinBio", "Configurations"]))
    h.set_value(cfgs, "DefaultConfiguration", *reg_sz("0"))

    c0 = ensure_key(h, BS.join(dev_parts + ["Device Parameters", "WinBio", "Configurations", "0"]))
    h.set_value(c0, "DatabaseId", *reg_sz(FP_DATABASE_ID))
    h.set_value(c0, "SensorMode", *reg_dword(smode))
    h.set_value(c0, "SystemSensor", *reg_dword(1))
    h.set_value(c0, "SensorAdapterBinary", *reg_sz(sensor_dll))
    h.set_value(c0, "EngineAdapterBinary", *reg_sz(engine_dll))
    h.set_value(c0, "StorageAdapterBinary", *reg_sz(storage_dll))

    h.finish()
    new_size = out_path.stat().st_size
    delta = new_size - orig_size
    assert delta >= 0 and (delta & 0xFFF) == 0, f"Unexpected non-page-aligned growth: {orig_size} -> {new_size}"
    print(
        f"[INFO] Patched {out_path} (in_seq={in_seq}, size={orig_size} -> {new_size}, "
        f"delta=+{delta} B, mode={mode}, acpi_only={acpi_only})"
    )
    verify_hive(out_path, acpi_only=acpi_only, mode=mode)


def main():
    raw = sys.argv[1:]
    acpi_only = False
    mode = "stage2"
    args = []
    i = 0
    while i < len(raw):
        if raw[i] == "--acpi-only":
            acpi_only = True
            i += 1
        elif raw[i] == "--mode" and i + 1 < len(raw):
            mode = raw[i + 1]
            i += 2
        elif raw[i].startswith("--mode="):
            mode = raw[i].split("=", 1)[1]
            i += 1
        else:
            args.append(raw[i])
            i += 1

    if mode not in ("stage1", "stage2"):
        print(f"ERROR: invalid --mode {mode!r} (expected stage2 or stage1)", file=sys.stderr)
        sys.exit(2)

    if len(args) == 3 and args[0] == "patch":
        patch_hive(Path(args[1]), Path(args[2]), acpi_only=acpi_only, mode=mode)
    elif len(args) == 2 and args[0] == "verify":
        verify_hive(Path(args[1]), acpi_only=acpi_only, mode=mode)
    else:
        print(
            "Usage:\n"
            "  stage_op3fpcwbdi_hive.py patch  [--mode stage2|stage1] [--acpi-only] <in_SYSTEM> <out_SYSTEM>\n"
            "  stage_op3fpcwbdi_hive.py verify [--mode stage2|stage1] [--acpi-only] <SYSTEM>",
            file=sys.stderr,
        )
        sys.exit(2)


if __name__ == "__main__":
    main()
