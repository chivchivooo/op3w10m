#!/usr/bin/env python3
"""Write the images from build_windows.py to the phone. ERASES sda15..sda19: Windows and everything in it.

  python3 install/write_windows.py ./out        phone in TWRP, new partition table already written (guide/2-partition.md)

Checks names, sizes and mounts first, reads everything back afterwards. Needs adb.
"""
import hashlib
import subprocess
import sys
import tempfile
from pathlib import Path

PARTS = [('EFIESP.img', 'sda15', 'EFIESP'), ('PLAT.img', 'sda17', 'PLAT'), ('MMOS.img', 'sda18', 'MMOS'),
         ('MainOS.img', 'sda16', 'MainOS'), ('Data.bin', 'sda19', 'Data')]
PIECE = 1 << 30


def adb(*command):
    r = subprocess.run(['adb', *command], stdin=subprocess.DEVNULL, capture_output=True)
    if r.returncode:
        sys.exit('FAILED: adb %s\n%s' % (' '.join(command), (r.stdout + r.stderr).decode(errors='replace')[-2000:]))
    return r.stdout.decode(errors='replace').replace('\r', '').strip()


def shell(command):
    return adb('shell', command)


def push(data, name='/tmp/op3w10m.part'):
    with tempfile.TemporaryDirectory() as folder:
        part = Path(folder) / 'part'
        part.write_bytes(data)
        adb('push', str(part), name)


def check(folder):
    for line in (folder / 'SHA256SUMS.txt').read_text().split('\n'):
        if line:
            want, name = line.split()
            with open(folder / name, 'rb') as f:
                if hashlib.file_digest(f, 'sha256').hexdigest() != want:
                    sys.exit('%s is damaged' % name)
    if shell('getprop ro.bootmode') != 'recovery' and adb('get-state') != 'recovery':
        sys.exit('Start TWRP first')
    mounts = shell('cat /proc/mounts')
    for name, device, label in PARTS:
        if device in mounts:
            sys.exit('%s is mounted: unmount it first' % device)
        found = shell('grep PARTNAME /sys/class/block/%s/uevent' % device)
        if found != 'PARTNAME=' + label:
            sys.exit('%s should be %s, but it is "%s". Nothing was written.' % (device, label, found))
        room = int(shell('blockdev --getsize64 /dev/block/' + device))
        need = (folder / name).stat().st_size
        if name == 'Data.bin':
            need = max((a + n) * 4096 for a, n in ranges(folder))
            if room - need > 1 << 20:
                sys.exit('Data.bin was built for another partition size (%d, phone %d)' % (need, room))
        if need > room:
            sys.exit('%s does not fit into %s' % (name, device))


def ranges(folder):
    return [tuple(map(int, line.split())) for line in (folder / 'Data.txt').read_text().split('\n') if line]


def write(folder, name, device):
    target, done, want = '/dev/block/' + device, 0, hashlib.sha256()
    places = ranges(folder) if name == 'Data.bin' else [(0, (folder / name).stat().st_size // 4096)]
    read = 'for r in %s; do dd if=%s bs=4096 skip=${r%%:*} count=${r#*:} 2>/dev/null; done | sha256sum' % (
        ' '.join('%d:%d' % p for p in places), target)
    with open(folder / name, 'rb') as f:
        while data := f.read(PIECE):
            want.update(data)
            push(data)
            at, commands = done // 4096, []
            passed = 0                                  # clusters of the file in front of this place
            for first, count in places:
                a, b = max(at, passed), min(at + len(data) // 4096, passed + count)
                if a < b:
                    commands.append('dd if=/tmp/op3w10m.part of=%s bs=4096 skip=%d seek=%d count=%d'
                                    % (target, a - at, first + a - passed, b - a))
                passed += count
            shell(' && '.join(commands) + ' && sync')
            done += len(data)
            print('  %s %d MB' % (name, done >> 20), flush=True)
    shell('rm -f /tmp/op3w10m.part; sync; echo 3 > /proc/sys/vm/drop_caches')
    if shell(read).split()[0] != want.hexdigest():
        sys.exit('%s: what was read back from %s is different. Do not start Windows, write it again.' % (name, device))
    print('  %s is on %s, read back and compared' % (name, device), flush=True)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    folder = Path(sys.argv[1])
    check(folder)
    if input('This erases sda15..sda19 of the connected phone. Type ERASE to go on: ') != 'ERASE':
        sys.exit('Nothing was written.')
    for name, device, _ in PARTS:
        write(folder, name, device)
    print('Done. Next: guide/4-boot-and-recovery.md')


if __name__ == '__main__':
    main()
