#!/usr/bin/env python3
"""Prepares an offline SYSTEM hive for USB accessories:

- the service op3usbc and the device ROOT\\OP3USBC\\0000;
- flash drives that announce themselves as UASP get the ordinary USB storage driver, Windows 10 Mobile has no other;
- the host controller does not go to sleep: on this phone it does not wake up when something is plugged in or out.

  python stage_op3usbc_hive.py <SYSTEM in> <SYSTEM out> [driver file name]     needs: python-registry, hivedit.py

The hive keeps its size. RoleSwitchMode in Control\\usb stays 2 (device), as the phone needs it.
"""
import os
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, os.environ.get("HIVEDIT_DIR", str(Path(__file__).resolve().parents[2] / "tools")))
from hivedit import Hive  # noqa: E402
from Registry import Registry  # noqa: E402

SZ, EXPAND, BINARY, DWORD, MULTI = 1, 2, 3, 4, 7
UASP, BULK = "Class_08&SubClass_06&Prot_62", "Class_08&SubClass_06&Prot_50"
HOST = "Enum\\URS\\VEN_QCOM&DEV_24B6&HOST\\3&3a032228&0&0\\Device Parameters\\WDF"
CS = "ControlSet001\\"


def sz(s):
    return (s + "\0").encode("utf-16le")


def key(h, path):
    nk = h.root
    for part in path.split("\\"):
        c = h.child(nk, part)
        nk = c if c is not None else h.add_key(nk, part)
    return nk


def main(src, dst, name="op3usbc.sys"):
    r = Registry.Registry(src)
    assert r.open(CS + "Control\\usb").value("RoleSwitchMode").value() == 2, "Control\\usb must keep the device role"
    r.open(CS + "Enum\\ACPI\\QCOM24B6\\2&daba3ff&0\\Device Parameters")
    size = Path(src).stat().st_size
    shutil.copyfile(src, dst)
    h = Hive(dst)
    s = key(h, CS + "Services\\op3usbc")
    for n, t, v in (("Type", DWORD, 1), ("Start", DWORD, 3), ("ErrorControl", DWORD, 0),
                    ("ImagePath", EXPAND, "\\SystemRoot\\System32\\drivers\\" + name), ("DisplayName", SZ, "OnePlus 3 USB accessories")):
        h.set_value(s, n, t, struct.pack("<I", v) if t == DWORD else sz(v))
    key(h, CS + "Services\\op3usbc\\Parameters")
    e = key(h, CS + "Enum\\ROOT\\OP3USBC\\0000")
    for n, t, v in (("HardwareID", MULTI, sz("ROOT\\OP3USBC") + b"\0\0"), ("Service", SZ, sz("op3usbc")),
                    ("ClassGUID", SZ, sz("{4d36e97d-e325-11ce-bfc1-08002be10318}")), ("ConfigFlags", DWORD, bytes(4)),
                    ("Capabilities", DWORD, bytes(4)), ("DeviceDesc", SZ, sz("OnePlus 3 USB accessories")), ("Mfg", SZ, sz("OnePlus")),
                    ("ContainerID", SZ, sz("{00000000-0000-0000-FFFF-FFFFFFFFFFFF}"))):
        h.set_value(e, n, t, v)
    db = r.open("DriverDataBase")
    known = db.subkey("DeviceIds").subkey("USB").subkey(BULK).value("usbstor.inf")
    h.set_value(key(h, "DriverDataBase\\DeviceIds\\USB\\" + UASP), "usbstor.inf", BINARY, known.raw_data())
    package = db.subkey("DriverInfFiles").subkey("usbstor.inf").value("Active").value()
    path = "DriverDataBase\\DriverPackages\\" + package + "\\Descriptors\\USB\\"
    for v in r.open(path + BULK).values():
        h.set_value(key(h, path + UASP), v.name(), v.value_type(), v.raw_data())
    h.set_value(key(h, CS + HOST), "IdleInWorkingState", DWORD, bytes(4))
    h.finish()
    assert Path(dst).stat().st_size == size, "the hive grew"
    r = Registry.Registry(dst)
    assert r.open(CS + "Services\\op3usbc").value("Start").value() == 3
    assert r.open(CS + "Enum\\ROOT\\OP3USBC\\0000").value("Service").value() == "op3usbc"
    assert len(r.open(path + UASP).values()) == 3 and r.open(CS + HOST).value("IdleInWorkingState").value() == 0


if __name__ == "__main__":
    main(*sys.argv[1:])
