#!/usr/bin/env python3
"""Build ready-to-write Windows partitions for the OnePlus 3. Runs as root on Linux or WSL2 and writes only to OUT.

  sudo python3 install/build_windows.py --ffu Elite_x3.ffu --phone ./backup --resources ./res1080 --out ./out

  --ffu        HP Elite x3 image, Windows 10.0.14393.953
  --phone      backup of YOUR OnePlus 3 (guide/1-backup.md)
  --resources  the two Microsoft packages with the 1080x1920 screen files (guide/3-install.md)

OUT gets EFIESP.img, MainOS.img, PLAT.img, MMOS.img, Data.bin with Data.txt, files/ (inputs for the boot image) and SHA256SUMS.txt.
Needs: wimlib, ntfs-3g, mtools, dosfstools, attr, bsdtar, clang, lld, llvm; pip: pefile capstone unicorn keystone-engine
"""
import argparse
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import uuid
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import op3_files  # noqa: E402
import settings  # noqa: E402
from ffu import Ffu  # noqa: E402
from hive import Hive  # noqa: E402
from ntfs_image import Image  # noqa: E402

HP_DISK = uuid.UUID('ae420040-13dd-41f2-ae7f-0dc35854c8d7')
CONFIG = 'Windows/System32/config/'
LIB = 'lib/%s.so'
PHONE = ['sda-gpt-primary-clean.bin', 'boot.img', 'aboot.img', 'modem.img', 'modemst1.img', 'modemst2.img', 'fsg.img',
         'bt_nv.bin', 'wlan_mac.bin', 'a530_zap.elf'] + [LIB % n for n in (
             'libmmcamera_imx298', 'libmmcamera_imx179', 'libchromatix_imx298_common',
             'libchromatix_imx298_default_preview', 'libois_rohm_bu63165gwl')]
TOOLS = 'wimlib-imagex mkntfs ntfs-3g umount mcopy mkfs.vfat getfattr setfattr bsdtar clang ld.lld lld-link llvm-objcopy'.split()


def step(text):
    print('==', text, flush=True)


def run(*command, **more):
    r = subprocess.run([str(c) for c in command], capture_output=True, **more)
    if r.returncode:
        sys.exit('FAILED: %s\n%s' % (' '.join(map(str, command)), (r.stdout + r.stderr).decode(errors='replace')[-3000:]))
    return r.stdout


def convert(source, target, size, label):
    """Copy an NTFS volume with 512-byte sectors into a new one with the 4096-byte sectors of the phone's storage."""
    with open(target, 'wb') as f:
        f.truncate(size)
    run('mkntfs', '-F', '-Q', '-s', '4096', '-c', '4096', '-p', '0', '-H', '255', '-S', '63', '-L', label, target)
    read = subprocess.Popen(['wimlib-imagex', 'capture', str(source), '-', '--pipable', '--compress=none'],
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    # apply stops before the end of the stream; cat takes the rest, so that capture does not fail
    write = subprocess.run(['sh', '-c', 'wimlib-imagex apply - 1 "$0" && cat > /dev/null', str(target)],
                           stdin=read.stdout, capture_output=True)
    read.stdout.close()
    if read.wait() or write.returncode:
        sys.exit('FAILED: copying %s\n%s' % (label, write.stderr.decode(errors='replace')[-2000:]))


def pieces(image, target):
    """Data is almost empty: keep only the used clusters. Data.txt lists where they belong (first cluster, count)."""
    volume = Image(image)
    used, total = volume.stream(6, ''), image.stat().st_size // 4096
    bits = bytearray(total)
    for i, byte in enumerate(used):
        if byte:
            for k in range(8):
                if byte >> k & 1 and 8 * i + k < total:
                    bits[8 * i + k] = 1
    bits[total - 1] = 1                         # spare copy of the boot sector
    found, at = [], 0
    while (at := bits.find(1, at)) >= 0:
        end = bits.find(0, at)
        end = total if end < 0 else end
        if found and at - found[-1][1] < 256:
            found[-1][1] = end
        else:
            found.append([at, end])
        at = end
    with open(target, 'wb') as out:
        for a, b in found:
            out.write(volume.map[a * 4096:b * 4096])
    target.with_suffix('.txt').write_text(''.join('%d %d\n' % (a, b - a) for a, b in found))


def fat(target, size, label, folder):
    target.unlink(missing_ok=True)
    with open(target, 'wb') as f:
        f.truncate(size << 20)
    run('mkfs.vfat', '-F', '16', '-S', '4096', '-s', '1', '-n', label, target)
    run('mcopy', '-Q', '-s', '-i', target, *sorted(folder.iterdir()), '::/')


class Mounted:
    """Write files into an NTFS image. A new file gets the access rules of a file that is already there."""

    def __init__(self, image, folder):
        self.root = folder
        folder.mkdir(exist_ok=True)
        run('ntfs-3g', '-o', 'streams_interface=none', image, folder)

    def close(self):
        run('umount', self.root)

    def find(self, path):
        at = self.root
        for part in path.split('/'):
            at = next((e for e in at.iterdir() if e.name.lower() == part.lower()), at / part)
        return at

    def rules(self, like):
        text = run('getfattr', '-h', '--only-values', '-n', 'system.ntfs_acl', like)
        assert len(text) > 20, like
        return '0x' + text.hex()

    def write(self, path, data, like=None):
        target = self.find(path)
        rules = self.rules(target if os.path.lexists(target) else self.find(like))
        if os.path.lexists(target):
            target.unlink()                     # compressed files cannot be overwritten
        target.write_bytes(data)
        run('setfattr', '-h', '-n', 'system.ntfs_acl', '-v', rules, target)
        assert self.rules(target) == rules and target.read_bytes() == data, path

    def folder(self, path, like):
        """Create the folder, also the ones above it, with the access rules of another one."""
        at, rules = self.root, self.rules(self.find(like))
        for part in path.split('/'):
            at = next((e for e in at.iterdir() if e.name.lower() == part.lower()), at / part)
            if not at.exists():
                at.mkdir()
                run('setfattr', '-h', '-n', 'system.ntfs_acl', '-v', rules, at)
                assert self.rules(at) == rules, path

    def overwrite(self, path, data):
        with open(self.find(path), 'r+b') as f:
            f.write(data)
            f.truncate(len(data))


def boot_files(phone, xbl, out):
    """What boot/grand_master_v3 needs besides the HP ACPI tables."""
    out.mkdir(exist_ok=True)
    boot = (phone / 'boot.img').read_bytes()
    assert boot[:8] == b'ANDROID!', 'boot.img is not an Android boot image: was Windows already in boot during the backup?'
    kernel, _, ramdisk, _, _, _, _, page = struct.unpack_from('<8I', boot, 8)
    second = page + (kernel + page - 1) // page * page
    unpack = zlib.decompressobj(31)
    unpack.decompress(boot[page:page + kernel])
    assert unpack.unused_data[:4] == b'\xd0\x0d\xfe\xed', 'no device tree behind the kernel'
    (out / 'stock-dtb-section.bin').write_bytes(unpack.unused_data)
    (out / 'stock-ramdisk.gz').write_bytes(boot[second:second + ramdisk])
    shutil.copyfile(phone / 'aboot.img', out / 'aboot.img')
    data, at, volume = xbl.read_bytes(), 0, bytearray()
    while (at := data.find(b'_FVH', at + 1)) >= 0:
        length = struct.unpack_from('<Q', data, at - 8)[0] if at >= 0x28 else 0
        if 0x1000 <= length <= 0x400000 and at - 0x28 + length <= len(data):
            volume += data[at - 0x28:at - 0x28 + length]
    volume = volume.ljust(0x180000, b'\xff')
    struct.pack_into('<QI', volume, 0x20, 0x180000, struct.unpack_from('<I', volume, 0x28)[0])
    struct.pack_into('<H', volume, 0x32, 0)
    struct.pack_into('<H', volume, 0x32, -sum(struct.unpack_from('<36H', volume)) & 0xFFFF)
    (out / 'elite-x3-uefi-nopatch.fd').write_bytes(volume)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ('ffu', 'phone', 'resources', 'out'):
        p.add_argument('--' + name, type=Path, required=True)
    a = p.parse_args()
    missing = ['tool ' + t for t in TOOLS if not shutil.which(t)]
    missing += ['file %s' % (a.phone / f) for f in PHONE if not (a.phone / f).is_file()]
    packages = [next(a.resources.glob('*%s_res_1080x1920.cbs_*.cab' % n), None) for n in ('production', 'mainos')]
    packages[1] = next(a.resources.glob('*prerelease_protected.mainos_res_1080x1920.cbs_*.cab'), None)
    if None in packages:
        missing.append('the two *_res_1080x1920.cbs_*.cab packages in %s' % a.resources)
    if os.geteuid():
        missing.append('root rights (sudo)')
    if missing:
        sys.exit('Missing:\n  ' + '\n  '.join(missing))
    out, work = a.out.resolve(), a.out.resolve() / 'work'
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    gpt = (a.phone / 'sda-gpt-primary-clean.bin').read_bytes()
    assert gpt[4096:4104] == b'EFI PART', 'sda-gpt-primary-clean.bin is not a partition table'
    data_size = (struct.unpack_from('<Q', gpt, 4096 + 48)[0] - 1159168 + 1) * 4096     # as in tools/make_op3_w10m_gpt.py
    assert data_size > 8 << 30

    step('1/6 HP image')
    image = Ffu(a.ffu)
    for name in ('MainOS', 'Data', 'EFIESP', 'PLAT', 'MMOS', 'XBL'):
        image.extract(name, work / (name + '.raw'))
    boot_files(a.phone, work / 'XBL.raw', out / 'files')

    step('2/6 MainOS and Data for 4096-byte sectors')
    convert(work / 'MainOS.raw', out / 'MainOS.img', 1048576 * 4096, 'MainOS')
    (work / 'MainOS.raw').unlink()
    convert(work / 'Data.raw', work / 'Data.img', data_size, 'Data')
    # Qualcomm's drivers create these in C:\ProgramData. If one is missing on Data, AccountProvSvc stops with "file not
    # found" and restarts the phone again and again.
    volume = Mounted(work / 'Data.img', work / 'mnt')
    try:
        for name in ('SFS', 'rfs/shared', 'rfs/msm/mpss/shared', 'rfs/msm/adsp/shared', 'rfs/mdm/mpss/shared',
                     'rfs/mdm/adsp/shared', 'rfs/mdm/sparrow/shared', 'rfs/apq/gnss/shared'):
            volume.folder('PROGRAMDATA/QUALCOMM/' + name, like='PROGRAMDATA')
    finally:
        volume.close()
    pieces(work / 'Data.img', out / 'Data.bin')

    step('3/6 drivers, firmware, sound')
    hp = Image(out / 'MainOS.img')
    files, fingerprint = op3_files.make(hp, a.phone, work / 'files')
    system, software = Hive(hp.read(CONFIG + 'SYSTEM')), Hive(hp.read(CONFIG + 'SOFTWARE'))
    hp.map.close()
    hp.file.close()
    screen = work / 'screen'
    for package in packages:
        folder = screen / package.stem
        folder.mkdir(parents=True)
        run('bsdtar', '-xf', package, '-C', folder, env={**os.environ, 'LC_ALL': 'C.UTF-8'})

    step('4/6 registry')
    for hive, first in ((system, settings.SYSTEM_FIRST), (software, settings.SOFTWARE_FIRST)):
        for setting in first:
            hive.set(*setting)
    settings.flash_drives(system)
    settings.volumes(system)
    refused = settings.started_by_loader(system) & {path.lower().rsplit('/', 1)[-1] for path in files}
    assert not refused, 'the boot loader would refuse %s' % refused

    step('5/6 writing into MainOS')
    volume, count = Mounted(out / 'MainOS.img', work / 'mnt'), 0
    try:
        for path, data in files.items():
            volume.write(path, data, like='Windows/System32/drivers/qcpep8996.sys')
        for source in sorted(screen.rglob('*')):
            parts = source.relative_to(screen).parts
            if source.is_file() and len(parts) > 3:
                path = '/'.join(parts[2:])
                like = path.replace('1080x1920', '1440x2560')
                parent = volume.find(path.rsplit('/', 1)[0])
                if not parent.exists():
                    parent.mkdir()
                    run('setfattr', '-h', '-n', 'system.ntfs_acl', '-v', volume.rules(volume.find(like.rsplit('/', 1)[0])), parent)
                volume.write(path, source.read_bytes(), like=like)
                count += 1
        assert count == 65, 'expected 65 screen files, found %d' % count
        for name, hive in (('SYSTEM', system), ('SOFTWARE', software)):
            volume.overwrite(CONFIG + name, hive.data())
            for log in ('.LOG1', '.LOG2'):
                volume.overwrite(CONFIG + name + log, b'')
    finally:
        volume.close()

    step('6/6 EFIESP, PLAT, MMOS')
    for name, size in (('EFIESP', 64), ('PLAT', 16), ('MMOS', 16)):
        folder = work / name
        folder.mkdir()
        run('mcopy', '-Q', '-s', '-m', '-i', work / (name + '.raw'), '::/*', folder)
        if name == 'EFIESP':
            bcd = next(folder.glob('[Ee][Ff][Ii]/[Mm]icrosoft/[Bb]oot/BCD'))
            data = bcd.read_bytes()
            assert data.count(HP_DISK.bytes_le) == 9, 'unexpected BCD'
            hive = Hive(data)
            settings.boot_menu(hive)
            bcd.write_bytes(hive.data())
            for log in bcd.parent.glob('BCD.LOG*'):
                log.unlink()
            apps = next(folder.glob('[Tt][Zz][Aa]pps'), folder / 'tzapps')
            apps.mkdir(exist_ok=True)
            (apps / 'fpctzapp.mbn').write_bytes(fingerprint)
        if name == 'PLAT':
            for source, target in (('modemst1.img', 'bootmodem_fs1'), ('modemst2.img', 'bootmodem_fs2'), ('fsg.img', 'bootmodem_fsg')):
                shutil.copyfile(a.phone / source, folder / target)
            (folder / 'bootmodem_fsc').write_bytes(bytes(4096))
            for table in ('mcfg', 'facp', 'facs', 'madt', 'gtdt', 'csrt'):
                shutil.copyfile(folder / 'ACPI' / (table + '.acp'), out / 'files' / (table + '.acp'))
        fat(out / (name + '.img'), size, name, folder)
    shutil.rmtree(work)
    with open(out / 'SHA256SUMS.txt', 'w', newline='\n') as sums:
        for name in ('EFIESP.img', 'MainOS.img', 'PLAT.img', 'MMOS.img', 'Data.bin', 'Data.txt'):
            with open(out / name, 'rb') as f:
                sums.write('%s  %s\n' % (hashlib.file_digest(f, 'sha256').hexdigest(), name))
    print('Ready:', out)


if __name__ == '__main__':
    main()
