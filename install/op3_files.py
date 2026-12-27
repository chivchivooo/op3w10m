"""Make every changed file of the port from the HP Elite x3 image and the backup of your own OnePlus 3."""
import importlib.util
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
PATCH = REPO / 'patchers'
DRIVERS = 'Windows/System32/drivers/'
SYSTEM = 'Windows/System32/'


def run(*command, **env):
    r = subprocess.run([str(c) for c in command], capture_output=True, text=True, env={**os.environ, **env})
    if r.returncode:
        sys.exit('FAILED: %s\n%s\n%s' % (' '.join(map(str, command)), r.stdout[-3000:], r.stderr[-3000:]))


def python(script, *arguments):
    run(sys.executable, PATCH / script, *arguments)


def module(script):
    spec = importlib.util.spec_from_file_location(Path(script).stem, PATCH / script)
    m = importlib.util.module_from_spec(spec)
    sys.path.insert(0, str((PATCH / script).parent))
    spec.loader.exec_module(m)
    return m


def join(folder, name, whole_head=False, padded=False):
    """Android keeps firmware in pieces (name.mdt, name.b00, ...), Windows wants one file."""
    head = (folder / (name + '.mdt')).read_bytes()
    assert head[:5] == b'\x7fELF\x01', name
    table, size, count = struct.unpack_from('<I', head, 28)[0], *struct.unpack_from('<HH', head, 42)
    out = bytearray(head if whole_head else head[:table + size * count])
    for i in range(count):
        offset, _, _, length = struct.unpack_from('<4I', head, table + i * size + 4)
        if length or padded:
            out.extend(bytes(max(0, offset + length - len(out))))
        if not length:
            continue
        part = (folder / ('%s.b%02d' % (name, i))).read_bytes()
        assert len(part) == length, '%s.b%02d' % (name, i)
        out[offset:offset + length] = part
    return bytes(out)


def make(hp, phone, work):
    """hp: ntfs_image.Image of MainOS; phone: backup folder; returns {path on MainOS: bytes} and the fingerprint app for EFIESP."""
    work.mkdir(parents=True, exist_ok=True)
    files = {}

    def stock(name, folder=DRIVERS):
        p = work / name
        p.write_bytes(hp.read(folder + name))
        return p

    def done(name, path, folder=DRIVERS):
        files[folder + name] = Path(path).read_bytes()

    # firmware signed for the OnePlus 3
    firmware = work / 'firmware'
    if not firmware.exists():
        firmware.mkdir()
        run('mcopy', '-n', '-s', '-i', phone / 'modem.img', '::/image/*', str(firmware) + '/')
    for source, target in (('modem', 'qcdsp28996.mbn'), ('adsp', 'qcadsp8996.mbn'), ('slpi', 'qcslpi8996.mbn'),
                           ('venus', 'qcvss8996.mbn')):
        files[SYSTEM + target] = join(firmware, source, padded=source == 'slpi')
    files[SYSTEM + 'qcdsp1v28996.mbn'] = (firmware / 'mba.mbn').read_bytes()
    files[SYSTEM + 'qcdxkmsuc8996.mbn'] = (phone / 'a530_zap.elf').read_bytes()
    fingerprint = join(firmware, 'fpctzapp', whole_head=True)

    # HP drivers, patched
    python('qctree_cpu0_fix/patch_qctree_cpu0.py', '-i', stock('QcTree8996.sys'), '-o', work / 'tree.sys')
    done('QcTree8996.sys', work / 'tree.sys')
    python('qcpep_op3/patch_qcpep.py', '--in-sys', stock('qcpep8996.sys'), '--out-sys', work / 'pep.sys')
    done('qcpep8996.sys', work / 'pep.sys')
    python('qcpmic_sid2_fix/patch_qcpmic_sid2.py', '--stock', stock('qcpmic8996.sys'), '--out', work / 'pmic1.sys')
    python('pmi8996_flash/patch_qcpmic_flash.py', '--in-sys', work / 'pmic1.sys', '--out-sys', work / 'pmic2.sys')
    done('qcpmic8996.sys', work / 'pmic2.sys')
    python('pmi8996_flash/patch_qccamflash.py', '--in-sys', stock('qccamflash8996.sys'), '--out-sys', work / 'flash.sys')
    done('qccamflash8996.sys', work / 'flash.sys')
    python('gpu_venus_sleep/patch_qcdxkm.py', stock('qcdxkm8996.sys'), work / 'dxkm.sys')
    done('qcdxkm8996.sys', work / 'dxkm.sys')
    python('usb_vbus/patch_ufxsynopsys.py', stock('ufxsynopsys.sys'), work / 'ufx.sys')
    done('ufxsynopsys.sys', work / 'ufx.sys')
    run('bash', PATCH / 'proximity/build_prox_hook.sh', work / 'prox.bin')
    python('proximity/patch_qcipcrouter.py', '--stock', stock('qcipcrouter8996.sys'), '--payload', work / 'prox.bin',
           '--out', work / 'router.sys')
    done('qcipcrouter8996.sys', work / 'router.sys')

    # cameras
    python('camera/patch_cci_clock_stretch.py', stock('qccamplatform8996.sys'), work / 'cci.sys')
    done('qccamplatform8996.sys', work / 'cci.sys')
    rear, front = 'qccamrearsensor_ov16860_16m_bayer8996.sys', 'qccamfrontsensor_imx268_8m_bayer8996.sys'
    python('camera/patch_ov16860_to_imx298.py', '--in-sys', stock(rear), '--from-libmmcamera',
           phone / 'lib/libmmcamera_imx298.so', '--out-sys', work / 'rear1.sys')
    python('camera/patch_imx298_color_af.py', '--in-sys', work / 'rear1.sys', '--op3-lib-dir', phone / 'lib',
           '--out-sys', work / 'rear2.sys')
    done(rear, work / 'rear2.sys')
    python('camera/patch_imx268_to_imx179_v2.py', '--in-sys', stock(front), '--from-libmmcamera',
           phone / 'lib/libmmcamera_imx179.so', '--out-sys', work / 'front1.sys')
    python('camera/patch_imx179_id_mask.py', '--in-sys', work / 'front1.sys', '--out-sys', work / 'front2.sys')
    python('camera/patch_imx179_phy_select.py', work / 'front2.sys', work / 'front3.sys')
    done(front, work / 'front3.sys')

    # Wi-Fi and Bluetooth addresses, sensors, Start layout
    address = re.search(rb'Intf0MacAddress=([0-9A-Fa-f]{12})', (phone / 'wlan_mac.bin').read_bytes())
    if not address:
        sys.exit('wlan_mac.bin has no Wi-Fi address in it')
    address = address.group(1).decode().upper()
    files[DRIVERS + 'macaddress.txt'] = ':'.join(address[i:i + 2] for i in range(0, 12, 2)).encode()     # no line end
    python('bluetooth/patch_bt_nvm_bdaddr.py', '-i', stock('nvm_tlv_3.2.bin'), '-o', work / 'nvm.bin',
           '--bt-nv', phone / 'bt_nv.bin')
    done('nvm_tlv_3.2.bin', work / 'nvm.bin')
    done('qcSensorsDefaults.conf', PATCH / 'sensors/qcSensorsDefaults.op3_v3.conf', SYSTEM)
    done('LayoutModification.xml', PATCH / 'hp_debloat/LayoutModification_op3_clean.xml', SYSTEM + 'Layouts/1/')

    # sound
    mic, voice = module('audio_acdb/build_mic_artifacts.py'), module('audio_acdb/build_voice_acdb_stage2.py')
    calibration = {n: hp.read(SYSTEM + n + '_cal_8996.acdb') for n in ('Codec', 'Handset', 'Headset', 'Speaker')}
    (work / 'Speaker_stock.acdb').write_bytes(calibration['Speaker'])
    python('audio_acdb/op3_mi2s_acdb.py', work / 'Speaker_stock.acdb', work / 'Speaker_mono.acdb', '--channels', '1')
    files[SYSTEM + 'Codec_cal_8996.acdb'] = mic.build_patched_codec_cal(calibration['Codec'])
    first = {'Handset': mic.build_patched_handset_cal(calibration['Handset']),
             'Headset': mic.build_patched_headset_cal(calibration['Headset']),
             'Speaker': mic.build_patched_speaker_cal((work / 'Speaker_mono.acdb').read_bytes())}
    for name, data in first.items():
        (work / (name + '_cal_8996.acdb')).write_bytes(data)
    voice.MIC_PREP, voice.OUT_DIR = work, work / 'voice'
    voice.OUT_DIR.mkdir(exist_ok=True)
    voice.main()
    for name in first:
        done(name + '_cal_8996.acdb', voice.OUT_DIR / (name + '_cal_8996.acdb'), SYSTEM)

    # own drivers
    for name in ('op3touch', 'op3batt', 'op3fpcwbdi', 'op3haptics', 'op3usbc'):
        run('bash', REPO / 'drivers' / name / ('build_%s.sh' % name), work / (name + '.sys'))
        done(name + '.sys', work / (name + '.sys'))
    return files, fingerprint
