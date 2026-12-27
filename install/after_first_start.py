#!/usr/bin/env python3
"""Second part of the settings. Run once, after Windows has started, connected to Wi-Fi and was shut down normally.

  python3 install/after_first_start.py          phone in TWRP; needs adb

The first start of Windows creates the Wi-Fi keys. The settings of the power driver are written again to be sure.
TWRP does not mount MainOS for writing after Windows was running, so the registry file is written over itself, to the
same clusters. The old one is kept as SYSTEM.before and written back if anything is wrong.
"""
import hashlib
import struct
import subprocess
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1] / 'tools')]
import settings  # noqa: E402
from hive import Hive  # noqa: E402
from ntfs_raw_read import attrs, fixup, runlist  # noqa: E402

DEVICE = '/dev/block/sda16'
FILE = '/tmp/w10m/Windows/System32/config/SYSTEM'
CLUSTER = 4096


def adb(*command, binary=False):
    r = subprocess.run(['adb', *command], stdin=subprocess.DEVNULL, capture_output=True)
    if r.returncode:
        sys.exit('FAILED: adb %s\n%s' % (' '.join(command)[:300], (r.stdout + r.stderr).decode(errors='replace')[-1500:]))
    return r.stdout if binary else r.stdout.decode(errors='replace').replace('\r', '').strip()


def look(command):
    """Run a command while MainOS is mounted read-only."""
    return adb('shell', 'mkdir -p /tmp/w10m && mount.ntfs -o ro %s /tmp/w10m 2>/dev/null; %s; r=$?; cd /; umount /tmp/w10m; exit $r'
               % (DEVICE, command))


def clusters(first, count):
    return adb('exec-out', 'dd if=%s bs=%d skip=%d count=%d 2>/dev/null' % (DEVICE, CLUSTER, first, count), binary=True)


def place(number):
    """[(first cluster, count)] of the contents of file number `number`"""
    boot = clusters(0, 1)
    assert boot[3:7] == b'NTFS' and struct.unpack_from('<H', boot, 11)[0] * boot[13] == CLUSTER
    n = struct.unpack_from('<b', boot, 0x40)[0]
    size, start = CLUSTER * n if n > 0 else 1 << -n, struct.unpack_from('<Q', boot, 0x30)[0]
    table = [(start, 1)]

    def record(i):
        want, at = i * size // CLUSTER, 0
        for first, count in table:
            if want < at + count:
                data = clusters(first + want - at, 1)[i * size % CLUSTER:][:size]
                break
            at += count
        else:
            sys.exit('The file table could not be read. Nothing was changed.')
        assert len(data) == size and data[:4] == b'FILE'
        return list(attrs(fixup(data)))

    table = [r for kind, a in record(0) if kind == 0x80 for r in runlist(a)]
    found, more = [], {number}
    for kind, a in record(number):
        if kind == 0x20:                                # the list of the other records of a file in many pieces
            assert not a[8], 'unexpected attribute list'
            v = a[struct.unpack_from('<H', a, 0x14)[0]:][:struct.unpack_from('<I', a, 0x10)[0]]
            at = 0
            while at < len(v):
                kind, length = struct.unpack_from('<IH', v, at)
                if kind == 0x80:
                    more.add(struct.unpack_from('<Q', v, at + 16)[0] & 0xFFFFFFFFFFFF)
                at += length
    for i in more:
        for kind, a in record(i):
            if kind == 0x80 and not a[9]:
                assert a[8] and not struct.unpack_from('<H', a, 12)[0], 'the file is compressed'
                found.append((struct.unpack_from('<Q', a, 0x10)[0], runlist(a)))
    runs = [r for _, part in sorted(found) for r in part]
    assert runs and all(first for first, _ in runs)
    return runs


def digest(runs):
    return adb('shell', 'for r in %s; do dd if=%s bs=%d skip=${r%%%%:*} count=${r#*:} 2>/dev/null; done | sha256sum'
               % (' '.join('%d:%d' % r for r in runs), DEVICE, CLUSTER)).split()[0]


def write(name, runs):
    adb('push', name, '/tmp/SYSTEM.part')
    commands, at = [], 0
    for first, count in runs:
        commands.append('dd if=/tmp/SYSTEM.part of=%s bs=%d skip=%d seek=%d count=%d' % (DEVICE, CLUSTER, at, first, count))
        at += count
    adb('shell', ' && '.join(commands) + ' && sync && rm /tmp/SYSTEM.part && echo 3 > /proc/sys/vm/drop_caches')


def main():
    if adb('get-state') != 'recovery':
        sys.exit('Start TWRP first')
    if 'sda16' in adb('shell', 'cat /proc/mounts'):
        sys.exit('sda16 is mounted: unmount it first')
    number = int(look('ls -i %s && cp %s /tmp/SYSTEM.before' % (FILE, FILE)).split()[0])
    adb('pull', '/tmp/SYSTEM.before', 'SYSTEM.before')
    adb('shell', 'rm /tmp/SYSTEM.before')
    data = Path('SYSTEM.before').read_bytes()
    if data[4:8] != data[8:12]:
        sys.exit('Windows was not shut down normally. Start it, power it off from the menu and try again. Nothing was changed.')
    hive = Hive(data, grow=False)           # Windows reads zeros behind the old end of the data
    if not settings.after_first_start(hive):
        sys.exit('No Wi-Fi keys yet: connect Windows to Wi-Fi once, power it off and try again. Nothing was changed.')
    replace(number, data, hive.data())
    print('Done. Start Windows.')


def replace(number, old, new):
    runs = place(number)
    room = sum(count for _, count in runs) * CLUSTER
    if new[0x28:0x2C] != old[0x28:0x2C] or len(new) > len(old) or len(old) > room:
        sys.exit('The new registry does not fit into the old file. Nothing was changed.')
    new += bytes(len(old) - len(new))
    # the rest of the last cluster stays as it is
    tail = b''.join(clusters(first, count) for first, count in runs)[len(old):]
    Path('SYSTEM.before').write_bytes(old + tail)
    Path('SYSTEM.new').write_bytes(new + tail)
    if digest(runs) != hashlib.sha256(old + tail).hexdigest():
        sys.exit('The registry file was not found where it should be. Nothing was changed.')
    write('SYSTEM.new', runs)
    if digest(runs) == hashlib.sha256(new + tail).hexdigest() and look('sha256sum ' + FILE).split()[0] == hashlib.sha256(new).hexdigest():
        return
    write('SYSTEM.before', runs)
    sys.exit('The registry was not written correctly. The old one %s.' % (
        'is back' if digest(runs) == hashlib.sha256(old + tail).hexdigest() else
        'could NOT be written back: do not start Windows, SYSTEM.before is the old file'))


if __name__ == '__main__':
    main()
