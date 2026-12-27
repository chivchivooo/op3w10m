#!/usr/bin/env python3
"""Second part of the settings. Run once, after Windows has started, connected to Wi-Fi and was shut down normally.

  python3 install/after_first_start.py          phone in TWRP; needs adb

The first start of Windows creates the Wi-Fi keys. The settings of the power driver are written again to be sure.
The old registry file is kept as SYSTEM.before and written back if anything is wrong.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import phone  # noqa: E402
import settings  # noqa: E402


def main():
    phone.ready()
    number, old, hive = phone.registry('SYSTEM')
    if not settings.after_first_start(hive):
        sys.exit('No Wi-Fi keys yet: connect Windows to Wi-Fi once, power it off and try again. Nothing was changed.')
    phone.write_registry('SYSTEM', number, old, hive)
    print('Done. Start Windows.')


if __name__ == '__main__':
    main()
