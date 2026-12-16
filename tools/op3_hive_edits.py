"""Offline edits for the OP3 W10M hives (after tools/hive_replay.py).

  python tools/op3_hive_edits.py software <SOFTWARE>   screen/lock idle timeouts -> 1800 s
  python tools/op3_hive_edits.py system <SYSTEM>       independent AutoLogger "OP3Trace" with the
                                                       Diagtrack listener's providers

Uses the alioth liveboot hivedit.Hive (cells go into existing free space; the file never grows).
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, __import__('os').environ.get('HIVEDIT_DIR', str(Path(__file__).resolve().parent)))
from hivedit import Hive, REG_DWORD, REG_SZ  # noqa: E402

REG_QWORD = 11
BS = chr(92)


def path(h, key):
    nk = h.root
    for part in key.split(BS):
        c = h.child(nk, part)
        nk = c if c is not None else h.add_key(nk, part)
    return nk


def dword(v): return REG_DWORD, struct.pack('<I', v)
def qword(v): return REG_QWORD, struct.pack('<Q', v)
def sz(v): return REG_SZ, (v + '\0').encode('utf-16le')


def software(p):
    h = Hive(p)
    nk = path(h, BS.join(['Microsoft', 'Shell', 'Timeouts']))
    for name in ('ACUserIdle', 'DCUserIdle', 'LockUserIdle'):
        h.set_value(nk, name, *dword(1800))
    h.finish()


def oobe(p):
    """Run OOBE again, with its UI (not headless); keep AppInstallerCompleted."""
    h = Hive(p)
    nk = path(h, BS.join(['Microsoft', 'Shell', 'OOBE']))
    for name, v in (('Done', 0), ('NextSection', 0), ('OobeHeadless', 0)):
        h.set_value(nk, name, *dword(v))
    h.finish()


def scale_software(p):
    """Undo the alioth 1440x2560 overrides; let the shell use the real panel size."""
    from Registry import Registry
    sid_root = BS.join(['Microsoft', 'Windows', 'CurrentVersion', 'SystemProtectedUserData'])
    sids = [s.name() for s in Registry.Registry(p).open(sid_root).subkeys()]
    import os
    h = Hive(p)
    # OP3_UIX=1080 (default) undoes the alioth overrides; OP3_UIX=1440 keeps them (bisect).
    if os.environ.get('OP3_UIX', '1080') == '1080':
        w, ht, lw, lh = 1080, 1920, 0, 0
    else:
        w, ht, lw, lh = 1440, 2560, 1440, 2560
    nk = path(h, BS.join(['Microsoft', 'Shell', 'LogicalResolution']))
    h.set_value(nk, 'Width', *dword(lw))
    h.set_value(nk, 'Height', *dword(lh))
    nk = path(h, BS.join(['Microsoft', 'UIX']))
    h.set_value(nk, 'ScreenResolution', *sz('%dx%d' % (w, ht)))
    h.set_value(nk, 'ResolutionOverrideWidth', *dword(w))
    h.set_value(nk, 'ResolutionOverrideHeight', *dword(ht))
    for sid in sids:
        k = BS.join([sid_root, sid, 'AnyoneRead', 'ScaleFactors'])
        c = h.root
        for part in k.split(BS):
            c = h.child(c, part) if c is not None else None
        if c is not None:
            # REG_BINARY, 32 bytes, dword at +8 = scale percent. All-zero bugchecks the
            # phone at ~95 s (2026-12-10); set an explicit value instead.
            pct = int(__import__('os').environ.get('OP3_SCALE_PERCENT', '250'))
            data = bytearray(32)
            data[8:12] = pct.to_bytes(4, 'little')
            h.set_value(c, 'ScaleFactors', 3, bytes(data))
            print('ScaleFactors =', pct, 'for', sid)
    h.finish()


def uix_ppvp(p):
    """UIXMobile: PixelsPerViewPixelOverride (DWORD, /100) = raw pixels per view pixel.
    With ResolutionOverride 1440x2560, 400 gives a 360x640 view (standard W10M phone)."""
    import os
    v = int(os.environ.get('OP3_PPVP', '400'))
    h = Hive(p)
    nk = path(h, BS.join(['Microsoft', 'UIX']))
    h.set_value(nk, 'PixelsPerViewPixelOverride', *dword(v))
    if os.environ.get('OP3_UIX_NO_WATCHDOG') == '1':
        # Software rendering at 4x is slow; keep the UIX watchdog from failing fast.
        h.set_value(nk, 'WatchDogTimeout', *dword(600000))
        h.set_value(nk, 'WatchDogFailFast', *dword(0))
        print('UIX watchdog: 600 s, no fail-fast')
    h.finish()
    print('PixelsPerViewPixelOverride =', v)


def scale_system(p):
    """EDID override for the BasicDisplay default monitor: 1080x1920, 68x122 mm."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from op3_edid import edid
    h = Hive(p)
    key = BS.join(['ControlSet001', 'Enum', 'DISPLAY', 'Default_Monitor', '1&8713bca&0&UID0',
                   'Device Parameters', 'EDID_OVERRIDE'])
    nk = path(h, key)
    h.set_value(nk, '0', 3, edid())
    h.finish()


def crashdump(p):
    """Small memory dump into the dedicated dump file (bugcheck code readable from TWRP)."""
    h = Hive(p)
    nk = path(h, BS.join(['ControlSet001', 'Control', 'CrashControl']))
    h.set_value(nk, 'CrashDumpEnabled', *dword(3))
    h.set_value(nk, 'DumpFileSize', *dword(64))
    h.finish()
    print('CrashDumpEnabled=3, DumpFileSize=64 MB')


def system(p):
    from Registry import Registry
    src = Registry.Registry(p).open(BS.join(['ControlSet001', 'Control', 'WMI', 'Autologger',
                                             'AutoLogger-Diagtrack-Listener']))
    providers = [(s.name(), {v.name(): v.value() for v in s.values()}) for s in src.subkeys()]
    h = Hive(p)
    base = BS.join(['ControlSet001', 'Control', 'WMI', 'Autologger', 'OP3Trace'])
    nk = path(h, base)
    for name, val in (('Guid', sz('{6F8E0C2A-3D1B-4E5F-9A7C-0B1D2E3F4A5B}')),
                      ('FileName', sz('C:' + BS + 'Data' + BS + 'PROGRAMDATA' + BS + 'OP3Trace.etl')),
                      ('Start', dword(1)), ('BufferSize', dword(64)), ('MaxFileSize', dword(64)),
                      ('FlushTimer', dword(1)), ('LogFileMode', dword(0x08000001))):
        h.set_value(nk, name, *val)
    for guid, vals in providers:
        if vals is None:
            continue
        pk = path(h, base + BS + guid)
        h.set_value(pk, 'Enabled', *dword(1))
        h.set_value(pk, 'EnableLevel', *dword(vals.get('EnableLevel', 5)))
        h.set_value(pk, 'EnableProperty', *dword(vals.get('EnableProperty', 0)))
        h.set_value(pk, 'MatchAnyKeyword', *qword(vals.get('MatchAnyKeyword', 0xFFFFFFFFFFFFFFFF)))
        h.set_value(pk, 'MatchAllKeyword', *qword(vals.get('MatchAllKeyword', 0)))
    h.finish()
    print('OP3Trace providers:', len([p for p in providers if p[1] is not None]))


def touch_system(p):
    """Register op3touch.sys HID minidriver service and ACPI\\OP3T0001\\0 device binding."""
    h = Hive(p)
    svc = path(h, BS.join(['ControlSet001', 'Services', 'op3touch']))
    h.set_value(svc, 'Type', *dword(1))          # SERVICE_KERNEL_DRIVER
    h.set_value(svc, 'Start', *dword(3))         # SERVICE_DEMAND_START
    h.set_value(svc, 'ErrorControl', *dword(1))  # SERVICE_ERROR_NORMAL
    h.set_value(svc, 'ImagePath', 2, (r'\SystemRoot\System32\Drivers\op3touch.sys' + '\0').encode('utf-16le'))
    h.set_value(svc, 'DisplayName', *sz('OnePlus 3 S3718AR HID Touch'))
    enum = path(h, BS.join(['ControlSet001', 'Enum', 'ACPI', 'OP3T0001', '0']))
    hwids = ('ACPI\\VEN_OP3T&DEV_0001\0ACPI\\OP3T0001\0*OP3T0001\0\0').encode('utf-16le')
    h.set_value(enum, 'HardwareID', 7, hwids)    # REG_MULTI_SZ
    h.set_value(enum, 'Service', *sz('op3touch'))
    h.set_value(enum, 'ClassGUID', *sz('{745a17a0-74d3-11d0-b6fe-00a0c90f57da}'))
    h.set_value(enum, 'ConfigFlags', *dword(0))
    h.finish()
    print('Registered Services\\op3touch and Enum\\ACPI\\OP3T0001\\0')


def bcd_testsigning(p):
    """Enable testsigning (16000049) and nointegritychecks (16000048) on Windows Loader."""
    h = Hive(p)
    base = BS.join(['Objects', '{7619dcc9-fafe-11d9-b411-000476eba25f}', 'Elements'])
    for code in ('16000048', '16000049'):
        ek = path(h, base + BS + code)
        h.set_value(ek, 'Element', 3, b'\x01')   # REG_BINARY boolean true
    h.finish()
    print('Enabled BCD nointegritychecks (16000048) and testsigning (16000049)')


def touch_diag_etw(p):
    """Add CodeIntegrity, Kernel-PnP, and Kernel-Process(ImageLoad) to OP3Trace AutoLogger."""
    h = Hive(p)
    base = BS.join(['ControlSet001', 'Control', 'WMI', 'Autologger', 'OP3Trace'])
    provs = [
        ('{4EE76BD8-3CF4-44A0-A0AC-3937643E37A3}', 5, 0xFFFFFFFFFFFFFFFF), # CodeIntegrity
        ('{9C205A39-1250-487D-ABD7-E831C6290539}', 5, 0xFFFFFFFFFFFFFFFF), # Kernel-PnP
        ('{22FB2CD6-0E7B-422B-A0C7-2FAD1FD0E716}', 5, 0x0000000000000050), # Kernel-Process (Process+Image)
    ]
    for guid, lvl, kw in provs:
        pk = path(h, base + BS + guid)
        h.set_value(pk, 'Enabled', *dword(1))
        h.set_value(pk, 'EnableLevel', *dword(lvl))
        h.set_value(pk, 'EnableProperty', *dword(0))
        h.set_value(pk, 'MatchAnyKeyword', *qword(kw))
        h.set_value(pk, 'MatchAllKeyword', *qword(0))
    h.finish()
    print('Added CodeIntegrity, Kernel-PnP, and Kernel-Process(ImageLoad) to OP3Trace')


if __name__ == '__main__':
    {'software': software, 'system': system, 'oobe': oobe,
     'scale_software': scale_software, 'scale_system': scale_system,
     'uix_ppvp': uix_ppvp, 'crashdump': crashdump,
     'touch_system': touch_system, 'bcd_testsigning': bcd_testsigning,
     'touch_diag_etw': touch_diag_etw}[sys.argv[1]](sys.argv[2])
