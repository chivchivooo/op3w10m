"""Build a 128-byte EDID 1.3 block for the OnePlus 3 panel (1080x1920 portrait, 5.5", ~68x122 mm).

  python tools/op3_edid.py <out.bin>
"""
import struct
import sys

H, V = 1080, 1920
HB, VB = 120, 40          # blanking
HFP, HSW, VFP, VSW = 40, 20, 10, 4
WMM, HMM = 68, 122        # image size in mm (5.5" 16:9)
REFRESH = 60


def edid():
    e = bytearray(128)
    e[0:8] = bytes([0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0])
    m = 'OPO'
    code = ((ord(m[0]) - 64) << 10) | ((ord(m[1]) - 64) << 5) | (ord(m[2]) - 64)
    struct.pack_into('>H', e, 8, code)          # manufacturer ID
    struct.pack_into('<H', e, 10, 0x0003)       # product code
    struct.pack_into('<I', e, 12, 1)            # serial
    e[16], e[17] = 1, 26                        # week 1, 2016
    e[18], e[19] = 1, 3                         # EDID 1.3
    e[20] = 0x80                                # digital input
    e[21], e[22] = (WMM + 5) // 10, (HMM + 5) // 10   # max image size, cm
    e[23] = 120                                 # gamma 2.2
    e[24] = 0x0A                                # RGB, preferred timing in DTD 1
    e[25:35] = bytes([0xEE, 0x91, 0xA3, 0x54, 0x4C, 0x99, 0x26, 0x0F, 0x50, 0x54])  # sRGB-ish chroma
    e[35:38] = b'\0\0\0'                        # no established timings
    e[38:54] = b'\x01' * 16                     # no standard timings
    clk = (H + HB) * (V + VB) * REFRESH // 10000          # 10 kHz units
    d = bytearray(18)
    struct.pack_into('<H', d, 0, clk)
    d[2], d[3] = H & 0xFF, HB & 0xFF
    d[4] = ((H >> 8) << 4) | (HB >> 8)
    d[5], d[6] = V & 0xFF, VB & 0xFF
    d[7] = ((V >> 8) << 4) | (VB >> 8)
    d[8], d[9] = HFP & 0xFF, HSW & 0xFF
    d[10] = ((VFP & 0xF) << 4) | (VSW & 0xF)
    d[11] = ((HFP >> 8) << 6) | ((HSW >> 8) << 4) | ((VFP >> 4) << 2) | (VSW >> 4)
    d[12], d[13] = WMM & 0xFF, HMM & 0xFF
    d[14] = ((WMM >> 8) << 4) | (HMM >> 8)
    d[17] = 0x1E                                # digital separate sync, +/+
    e[54:72] = d
    name = bytearray(18)
    name[3] = 0xFC
    name[5:18] = b'OnePlus3 AMO\n'.ljust(13, b' ')
    e[72:90] = name
    rng = bytearray(18)
    rng[3] = 0xFD
    rng[5:18] = bytes([50, 75, 30, 160, clk // 1000 + 1, 0, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20])
    e[90:108] = rng
    dummy = bytearray(18)
    dummy[3] = 0x10
    e[108:126] = dummy
    e[126] = 0                                  # no extensions
    e[127] = (-sum(e[:127])) & 0xFF
    assert sum(e) % 256 == 0
    return bytes(e)


if __name__ == '__main__':
    open(sys.argv[1], 'wb').write(edid())
    print('EDID written:', sys.argv[1])
