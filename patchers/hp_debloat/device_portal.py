#!/usr/bin/env python3
"""Switch the Device Portal of an installed Windows on or off. remove_hp_apps_live.py needs it to remove the HP apps.

  python3 patchers/hp_debloat/device_portal.py on       phone in TWRP, Windows was shut down normally; needs adb
  python3 patchers/hp_debloat/device_portal.py off      afterwards: while it is on, anyone with the cable gets in without a PIN

The old registry files are kept as SYSTEM.before and SOFTWARE.before.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'install'))
import phone  # noqa: E402
from hive import DWORD  # noqa: E402

PORTAL = 'Microsoft\\Windows\\CurrentVersion\\WebManagement\\'
UNLOCK = 'Microsoft\\Windows\\CurrentVersion\\AppModelUnlock'
# key, value, on, off
SYSTEM = [('ControlSet001\\Services\\WebManagement', 'Start', 2, 4)]
SOFTWARE = [
    (PORTAL + 'Core', 'uninstallPolicies', 0, 14),                      # 14 protects three of the HP apps
    (PORTAL + 'Service', 'HttpPort', 80, 80),
    (PORTAL + 'Service', 'HttpsPort', 443, 443),
    (PORTAL + 'Service', 'EncryptionMode', 2, 3),
    (PORTAL + 'Service', 'ProtectionMode', 0, 3),
    (PORTAL + 'Service', 'RequireDevUnlock', 0, 1),
    (PORTAL + 'Service', 'UseDefaultAuthorizer', 0, 1),
    (PORTAL + 'Service', 'UseDynamicPorts', 0, 0),
    (PORTAL + 'Authentication', 'Disabled', 1, 0),                      # no PIN
    (PORTAL + 'Authentication', 'DisableLockScreenCheck', 1, 0),
    (UNLOCK, 'AllowDevelopmentWithoutDevLicense', 1, 0),
    (UNLOCK, 'AllowAllTrustedApps', 1, 0)]


def main():
    if sys.argv[1:] not in (['on'], ['off']):
        sys.exit(__doc__)
    on = sys.argv[1] == 'on'
    phone.ready()
    files = []
    for name, values in (('SYSTEM', SYSTEM), ('SOFTWARE', SOFTWARE)):   # read and change both before anything is written
        number, old, hive = phone.registry(name)
        for path, value, yes, no in values:
            hive.set(path, value, DWORD, yes if on else no)
        files.append((name, number, old, hive))
    for file in files if on else files[::-1]:
        phone.write_registry(*file)
    print('The Device Portal is %s. Start Windows.' % sys.argv[1])


if __name__ == '__main__':
    main()
