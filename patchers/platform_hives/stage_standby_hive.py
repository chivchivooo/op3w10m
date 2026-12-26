#!/usr/bin/env python3
r"""
Power and standby settings for the SYSTEM hive. Use them together with the
boot/grand_master_v3 image, patchers/qcpep_op3 and the op3touch.sys from this
repo.

Do NOT use this with the v2 image: v2 has wrong CPU idle parameters, and the
phone can reset in standby.

  - qcpep: Start = 3, because the Windows loader refuses the patched driver
    with Start = 0.
  - qcpep: allow the CPU, L2 and cluster idle states that work on the OnePlus 3.
    DisableCCI=5 keeps M4M M3 off, which resets the phone.
  - Wi-Fi: allow D3cold, keep PCIe ASPM and L1 substates off.
  - Standby watchdogs off. They reset the phone after some minutes in standby.
  - storufs: LinkTimeout = 1 second.

Run it twice: before the first start of Windows, and again after it. The first
start installs qcpep and resets its settings, and the Wi-Fi keys exist only
after Wi-Fi has worked once.

Usage: python3 stage_standby_hive.py <SYSTEM.in> <SYSTEM.out>
"""
import os
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, os.environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
from hivedit import Hive, REG_DWORD  # noqa: E402

CS = "ControlSet001"
QCPEP = {
    "DisableIdleCallbacks": 0,
    "DisableCpuVdd": 0xF0,       # C4 on, C4_HYP off, on all four CPUs
    "DisableL2Ret": 0,
    "DisableL2Collapse": 0,
    "DisableCCI": 5,             # M4M M2 and M3+RPM on, M3 off
    "DisableCXO": 0,
    "DisableVddMin": 1,
    "DisableBWMonBusDCVS": 1,
    "DisableAVS": 1,
    "DisableLMHIntensityRead": 1,
    "DisableTransientResponse": 1,
    "DisableCpuRet": 0xFF,
    "DisableL2GDHS": 3,
    "EnableProcessorManagement": 1,
    "DisablePCE": 0,
}
POWER = {name: 0 for name in (
    "DripsWatchdogTimeout", "DripsWatchdogAction", "PdcCsEntryShellTimeout", "PdcCsEntryPlmTimeout",
    "PdcCsEntryLowPowerTimeout", "PdcCsEntryResiliencyNotificationTimeout", "PdcCsEntryAction",
    "WatchdogWorkOrderTimeout")}
WIFI_CLASS = {
    "D3ColdSupported": 1, "PcieL1ssConfig": 0, "PcieL1RestoreWAR": 0,
    "wowEnable": 1, "gAOACSupported": 1, "IdlePowerSave": 1,
}
PCI_POWER_KEY = "e5b3b5ac-9725-4f78-963f-03dfb1d828c7"


def find(h, path, start=None):
    node = h.root if start is None else start
    for part in path.split("\\"):
        node = h.child(node, part)
        if node is None:
            return None
    return node


def need(h, path):
    node = find(h, path)
    if node is None:
        raise SystemExit(f"missing key {path}; nothing changed")
    return node


def values(h, node):
    """name -> (vk cell, data)"""
    out = {}
    count = h.u32(node, 0x24)
    for i in range(count):
        vk = h.u32(h.u32(node, 0x28), 4 * i)
        cell = h.cell(vk)
        name = bytes(h.d[cell + 0x14:cell + 0x14 + h.u16(vk, 2)])
        name = name.decode("latin-1" if h.u16(vk, 0x10) & 1 else "utf-16le")
        size = h.u32(vk, 4)
        if size & 0x80000000:
            data = struct.pack("<I", h.u32(vk, 8))[:size & 0x7FFFFFFF]
        else:
            data = bytes(h.d[h.cell(h.u32(vk, 8)):][:size]) if size else b""
        out[name.upper()] = (vk, data)
    return out


def set_dwords(h, node, wanted):
    for name, value in wanted.items():
        h.set_value(node, name, REG_DWORD, struct.pack("<I", value))


def delete_dword(h, node, name):
    current = values(h, node)
    if name.upper() not in current:
        return
    vk = current[name.upper()][0]
    if not h.u32(vk, 4) & 0x80000000:
        raise SystemExit(f"{name} is not a DWORD")
    keep = [v for v, _ in current.values() if v != vk]
    if keep:
        at = h.cell(h.u32(node, 0x28))
        h.d[at:at + 4 * len(keep)] = struct.pack(f"<{len(keep)}I", *keep)
    else:
        h.free(h.u32(node, 0x28))
        h.w32(node, 0x28, 0xFFFFFFFF)
    h.w32(node, 0x24, len(keep))
    h.free(vk)


def pci_power_keys(h, prefix):
    """Power keys of all instances of a PCI device."""
    out = []
    pci = find(h, CS + r"\Enum\PCI")
    for device in h.subkeys(pci) if pci is not None else []:
        if h.name(device).upper().startswith(prefix):
            for instance in h.subkeys(device):
                node = find(h, "Device Parameters\\" + PCI_POWER_KEY, instance)
                if node is not None:
                    out.append(node)
    return out


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    src, dst = (Path(a).resolve() for a in sys.argv[1:])
    if src == dst:
        raise SystemExit("input and output must be different files")
    raw = src.read_bytes()
    if raw[:4] != b"regf" or raw[4:8] != raw[8:12]:
        raise SystemExit("not a clean hive: replay SYSTEM.LOG1/LOG2 with tools/hive_replay.py first")

    # Work on a temporary copy, so a refusal leaves no output file
    tmp = dst.with_name(dst.name + ".tmp")
    shutil.copyfile(src, tmp)
    try:
        h = Hive(str(tmp))
        qcpep = need(h, CS + r"\Services\qcpep\Parameters")
        wifi = [k for k in h.subkeys(need(h, CS + r"\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}"))
                if values(h, k).get("MATCHINGDEVICEID", (0, b""))[1].decode("utf-16le").rstrip("\0").upper()
                == r"PCI\VEN_168C&DEV_003E"]
        root_port, adapter = pci_power_keys(h, "VEN_17CB&DEV_0104"), pci_power_keys(h, "VEN_168C&DEV_003E")

        set_dwords(h, need(h, CS + r"\Services\qcpep"), {"Start": 3})
        set_dwords(h, qcpep, QCPEP)
        set_dwords(h, need(h, CS + r"\Control\Power"), POWER)
        set_dwords(h, need(h, CS + r"\Control\Session Manager\Power"),
                   {"WatchdogSleepTimeout": 0, "WatchdogResumeTimeout": 0})
        for node in wifi:
            set_dwords(h, node, WIFI_CLASS)
        for node in root_port:
            # Without this value the root port stays on until its driver allows D3cold
            delete_dword(h, node, "D3ColdSupported")
            set_dwords(h, node, {"ASPMOptOut": 1})
        for node in adapter:
            set_dwords(h, node, {"D3ColdSupported": 1, "IoNotRequired": 1, "ASPMOptOut": 1})

        node = need(h, CS + r"\Services\storufs")
        for part in ("Parameters", "Device"):
            node = h.child(node, part) or h.add_key(node, part)
        set_dwords(h, node, {"LinkTimeout": 1})
        h.finish()
        if tmp.stat().st_size != len(raw):
            raise SystemExit("the hive changed size; nothing written")
        os.replace(tmp, dst)
    finally:
        tmp.unlink(missing_ok=True)
    print(f"{dst}: settings written, {len(raw)} bytes")
    if not (wifi and root_port and adapter):
        print("Wi-Fi keys are not there yet: run this again after Windows has started with Wi-Fi")


if __name__ == "__main__":
    main()
