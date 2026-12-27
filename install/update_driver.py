#!/usr/bin/env python3
"""Replace one driver of an installed Windows with a newer build. Everything else stays as it is.

  python3 install/update_driver.py op3batt.sys            phone in TWRP, Windows was shut down normally; needs adb
  python3 install/update_driver.py --back op3batt.sys     put back the one from before (op3batt.sys.before)

The new driver must not be larger than the old one. A larger one needs a new build of Windows (build_windows.py).
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import phone  # noqa: E402
import settings  # noqa: E402

DRIVERS = 'Windows/System32/Drivers/'


def checksum(data):
    """Checksum of a Windows program; Windows does not start a driver with a wrong one."""
    at = struct.unpack_from('<I', data, 0x3C)[0] + 88
    even = data + bytes(len(data) % 2)
    total = sum(struct.unpack('<%dH' % (len(even) // 2), even)) - sum(struct.unpack_from('<2H', data, at))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return total + len(data)


def check(data):
    pe = struct.unpack_from('<I', data, 0x3C)[0] if data[:2] == b'MZ' and len(data) > 0x400 else 0
    if not 0 < pe < len(data) - 0x100 or data[pe:pe + 6] != b'PE\0\0\xc4\x01':
        sys.exit('This is not a driver for Windows 10 Mobile (ARM)')
    if struct.unpack_from('<I', data, pe + 88)[0] != checksum(data):
        sys.exit('The checksum of the driver is wrong: the file is damaged')


def fill(data, size):
    """Zeros behind the end of a shorter driver: the size of the file on the phone does not change."""
    if len(data) == size:
        return data
    data = bytearray(data + bytes(size - len(data)))
    struct.pack_into('<I', data, struct.unpack_from('<I', data, 0x3C)[0] + 88, checksum(bytes(data)))
    return bytes(data)


def main():
    back = sys.argv[1:2] == ['--back']
    if len(sys.argv) != 2 + back or sys.argv[-1].startswith('-'):
        sys.exit(__doc__)
    source = Path(sys.argv[-1])
    if back:
        source = Path(source.name + '.before')
    if not source.is_file():
        sys.exit('%s is missing' % source)
    data, wanted = source.read_bytes(), Path(sys.argv[-1]).name.lower()
    phone.ready()
    names = [n for n in phone.look('ls ' + phone.ROOT + DRIVERS).split('\n') if n.lower() == wanted]
    if len(names) != 1 or not wanted.endswith('.sys'):
        sys.exit('%s is not in the Drivers folder of the phone. Nothing was changed.' % wanted)
    if wanted in settings.started_by_loader(phone.registry('SYSTEM')[2]):
        sys.exit('The boot loader starts %s and refuses changed drivers. Nothing was changed.' % wanted)
    number, old = phone.fetch(DRIVERS + names[0])
    if back:
        data = data[:len(old)]                          # the file has whole clusters
    check(data)
    if len(data) > len(old):
        sys.exit('The new driver has %d bytes, there is room for %d. Nothing was changed.' % (len(data), len(old)))
    data = fill(data, len(old))
    if data == old:
        sys.exit('This driver is already on the phone. Nothing was changed.')
    phone.replace(DRIVERS + names[0], number, old, data)
    print('Done. The driver from before is in %s.before. Start Windows.' % names[0])


if __name__ == '__main__':
    main()
