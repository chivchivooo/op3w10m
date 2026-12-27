"""Change files of an installed Windows while the phone is in TWRP.

TWRP does not mount MainOS for writing after Windows was running, so a file is written over itself, to the same clusters.
Its size and its access rules stay as they are. The old file is kept as NAME.before and written back if anything is wrong.
"""
import hashlib
import struct
import subprocess
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1] / 'tools')]
from hive import Hive  # noqa: E402
from ntfs_raw_read import attrs, fixup, runlist  # noqa: E402

DEVICE = '/dev/block/sda16'
ROOT = '/tmp/w10m/'
CONFIG = 'Windows/System32/config/'
CLUSTER = 4096


def adb(*command, binary=False):
    r = subprocess.run(['adb', *command], stdin=subprocess.DEVNULL, capture_output=True)
    if r.returncode:
        sys.exit('FAILED: adb %s\n%s' % (' '.join(command)[:300], (r.stdout + r.stderr).decode(errors='replace')[-1500:]))
    return r.stdout if binary else r.stdout.decode(errors='replace').replace('\r', '').strip()


def ready():
    if adb('get-state') != 'recovery':
        sys.exit('Start TWRP first')
    if 'sda16' in adb('shell', 'cat /proc/mounts'):
        sys.exit('sda16 is mounted: unmount it first')


def look(command):
    """Run a command while MainOS is mounted read-only."""
    return adb('shell', 'mkdir -p /tmp/w10m && mount.ntfs -o ro %s /tmp/w10m 2>/dev/null; %s; r=$?; cd /; umount /tmp/w10m; exit $r'
               % (DEVICE, command))


def fetch(path):
    """Number and contents of a file"""
    number = int(look('ls -i {0} && cp {0} /tmp/file.part'.format(ROOT + path)).split()[0])
    adb('pull', '/tmp/file.part', 'file.part')
    adb('shell', 'rm /tmp/file.part')
    data = Path('file.part').read_bytes()
    Path('file.part').unlink()
    return number, data


def clusters(first, count):
    return adb('exec-out', 'dd if=%s bs=%d skip=%d count=%d 2>/dev/null' % (DEVICE, CLUSTER, first, count), binary=True)


def place(number):
    """[(first cluster, count)] of file number `number` and how many bytes of it are in use.

    Windows makes files longer in advance: behind the bytes in use the file reads as zeros, whatever is in the clusters.
    """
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
    found, more, used = [], {number}, 0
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
                first = struct.unpack_from('<Q', a, 0x10)[0]
                found.append((first, runlist(a)))
                if not first:
                    used = struct.unpack_from('<Q', a, 0x38)[0]
    runs = [r for _, part in sorted(found) for r in part]
    assert runs and all(first for first, _ in runs)
    return runs, used


def digest(runs):
    return adb('shell', 'for r in %s; do dd if=%s bs=%d skip=${r%%%%:*} count=${r#*:} 2>/dev/null; done | sha256sum'
               % (' '.join('%d:%d' % r for r in runs), DEVICE, CLUSTER)).split()[0]


def write(name, runs):
    adb('push', name, '/tmp/file.part')
    commands, at = [], 0
    for first, count in runs:
        commands.append('dd if=/tmp/file.part of=%s bs=%d skip=%d seek=%d count=%d' % (DEVICE, CLUSTER, at, first, count))
        at += count
    adb('shell', ' && '.join(commands) + ' && sync && rm /tmp/file.part && echo 3 > /proc/sys/vm/drop_caches')


def replace(path, number, old, new):
    """Write `new` over the file. It has to be as long as `old`."""
    name, (runs, used) = path.rsplit('/', 1)[-1], place(number)
    if len(new) != len(old) or len(old) > sum(count for _, count in runs) * CLUSTER or new[used:] != old[used:]:
        sys.exit('The new %s does not fit into the old file. Nothing was changed.' % name)
    raw = b''.join(clusters(first, count) for first, count in runs)
    if raw[:used] != old[:used] or any(old[used:]):
        sys.exit('%s was not found where it should be. Nothing was changed.' % name)
    data = new[:used] + raw[used:]
    before, after = hashlib.sha256(raw).hexdigest(), hashlib.sha256(data).hexdigest()
    Path(name + '.before').write_bytes(raw)
    Path(name + '.new').write_bytes(data)
    write(name + '.new', runs)
    if digest(runs) == after and look('sha256sum ' + ROOT + path).split()[0] == hashlib.sha256(new).hexdigest():
        return
    write(name + '.before', runs)
    sys.exit('%s was not written correctly. The old one %s.' % (
        name, 'is back' if digest(runs) == before else
        'could NOT be written back: do not start Windows, %s.before is the old file' % name))


def registry(name):
    """Number, contents and Hive of SYSTEM or SOFTWARE"""
    number, data = fetch(CONFIG + name)
    if data[4:8] != data[8:12]:
        sys.exit('Windows was not shut down normally. Start it, power it off from the menu and try again. Nothing was changed.')
    return number, data, Hive(data, grow=False)         # Windows reads zeros behind the old end of the data


def write_registry(name, number, old, hive):
    new = hive.data()
    if new[0x28:0x2C] != old[0x28:0x2C] or len(new) > len(old):
        sys.exit('The new registry does not fit into the old file. Nothing was changed.')
    replace(CONFIG + name, number, old, new + bytes(len(old) - len(new)))
