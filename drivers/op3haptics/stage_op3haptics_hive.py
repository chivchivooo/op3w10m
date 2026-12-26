#!/usr/bin/env python3
"""Points the vibrator device (service hwnhaptics) of an offline SYSTEM hive at op3haptics.sys, or back at the
original driver. Changes one value in place; the hive keeps its size. Needs: pip install python-registry.

  python3 stage_op3haptics_hive.py <SYSTEM> <SYSTEM.new> [--original]
"""
import struct
import sys
from pathlib import Path

from Registry import Registry

NAMES = {False: 'op3haptics.sys', True: 'qchwnhaptics8996.sys'}


def main(source, target, original=False):
    data = bytearray(Path(source).read_bytes())
    if data[:4] != b'regf' or data[4:8] != data[8:12]:
        sys.exit('not a clean registry hive: shut Windows down properly first')
    hive = Registry.Registry(source)
    control_set = hive.open('Select').value('Current').value()
    value = hive.open('ControlSet%03d\\Services\\hwnhaptics' % control_set).value('ImagePath')
    vk = value._vkrecord.offset()
    assert data[vk:vk + 2] == b'vk'
    cell = 0x1000 + struct.unpack_from('<I', data, vk + 8)[0]
    room = -struct.unpack_from('<i', data, cell)[0] - 4
    path = ('\\SystemRoot\\System32\\drivers\\' + NAMES[original] + '\0').encode('utf-16le')
    if len(path) > room:
        sys.exit('no room for the path (%d of %d bytes)' % (len(path), room))
    data[cell + 4:cell + 4 + room] = path.ljust(room, b'\0')
    struct.pack_into('<I', data, vk + 4, len(path))
    Path(target).write_bytes(data)
    print(value.value().rstrip('\0'), '->',
          Registry.Registry(target).open('ControlSet%03d\\Services\\hwnhaptics' % control_set).value('ImagePath').value())


if __name__ == '__main__':
    if len(sys.argv) not in (3, 4) or sys.argv[3:] not in ([], ['--original']):
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2], len(sys.argv) == 4)
