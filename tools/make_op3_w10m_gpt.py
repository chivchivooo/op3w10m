"""Build updated 4K-sector GPT (primary + backup) for OnePlus 3 /dev/block/sda.
Preserves sda1..sda14 bit-for-bit; replaces sda15 (userdata) with:
  sda15: EFIESP (64 MiB, Basic Data like in the HP image: Windows mounts no EFI System Partition at C:\\EFIESP)
  sda16: MainOS (4096 MiB, Basic Data, Elite x3 BCD PartGUID)
  sda17: PLAT   (16 MiB, Basic Data)
  sda18: MMOS   (16 MiB, Basic Data)
  sda19: Data   (~49.5 GiB remaining space, Basic Data)
The disk gets the GUID of the HP Elite x3: StorSvc.dll looks for it, and without it the shell does not start.
Writing your original GPT backup back also brings the old GUID back.

Usage:
  python make_op3_w10m_gpt.py --backup sda-gpt-primary-clean.bin --out-pri sda-w10m-primary.bin --out-bak sda-w10m-backup.bin
"""
import argparse, struct, uuid, zlib
from pathlib import Path

BLK = 4096

NO_LETTER      = 1 << 63
BASIC_DATA     = uuid.UUID("ebd0a0a2-b9e5-4433-87c0-68b6b72699c7")
EFIESP_UNIQ    = uuid.UUID("8183040a-8b44-4592-92f7-c6d9ee0560f7")
MAINOS_UNIQ    = uuid.UUID("a76b8ce2-0187-4c13-8fca-8651c9b0620a")
PLAT_UNIQ      = uuid.UUID("543c031a-4cb6-4897-affe-4b485768a8ad")
MMOS_UNIQ      = uuid.UUID("21686148-6449-6e6f-744e-656564454649")
DATA_UNIQ      = uuid.UUID("77771010-1111-4444-8888-000000000001")
HP_DISK        = uuid.UUID("ae420040-13dd-41f2-ae7f-0dc35854c8d7")

def make_entry(tguid, uguid, first_lba, last_lba, attrs, name):
    name_b = name.encode("utf-16le")
    assert len(name_b) <= 72
    return (
        tguid.bytes_le
        + uguid.bytes_le
        + struct.pack("<QQQ", first_lba, last_lba, attrs)
        + name_b.ljust(72, b"\x00")
    )

def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--backup", required=True, type=Path, help="Original 64 KiB (16x4K) clean sda primary GPT dump")
    ap.add_argument("--out-pri", required=True, type=Path, help="Output primary GPT write blob (LBA 1..2)")
    ap.add_argument("--out-bak", required=True, type=Path, help="Output backup GPT write blob (alt_lba-1..alt_lba)")
    args = ap.parse_args()

    raw = args.backup.read_bytes()
    assert len(raw) == 16 * BLK
    hdr = bytearray(raw[BLK:2*BLK])
    assert hdr[:8] == b"EFI PART"
    hdr_sz = struct.unpack_from("<I", hdr, 12)[0]
    orig_crc = struct.unpack_from("<I", hdr, 16)[0]
    chk = bytearray(hdr[:hdr_sz])
    struct.pack_into("<I", chk, 16, 0)
    assert crc32(chk) == orig_crc, "Original primary GPT header CRC mismatch!"

    my_lba, alt_lba, first_lba, last_lba = struct.unpack_from("<QQQQ", hdr, 24)
    disk_guid = uuid.UUID(bytes_le=bytes(hdr[56:72]))
    hdr[56:72] = HP_DISK.bytes_le
    pe_lba, old_nents, ent_sz = struct.unpack_from("<QII", hdr, 72)
    assert (my_lba, first_lba, pe_lba, ent_sz) == (1, 6, 2, 128)
    print(f"Verified original GPT: DiskGUID={disk_guid}, alt_lba={alt_lba}, last_lba={last_lba}, old_nents={old_nents}")

    new_nents = 32  # 32 * 128 = 4096 bytes (fits in 1 4K LBA)
    ents = bytearray(new_nents * ent_sz)
    ents[:14 * ent_sz] = raw[2*BLK : 2*BLK + 14*ent_sz]

    s14, e14 = struct.unpack_from("<QQ", ents, 13*ent_sz + 32)
    assert e14 == 85887, f"Unexpected sda14 end {e14}"

    specs = [
        (14, BASIC_DATA,   EFIESP_UNIQ,   86016,   102399, NO_LETTER, "EFIESP"),  # 64 MiB
        (15, BASIC_DATA,   MAINOS_UNIQ,  102400,  1150975, 0, "MainOS"),  # 4096 MiB
        (16, BASIC_DATA,   PLAT_UNIQ,   1150976,  1155071, NO_LETTER, "PLAT"),    # 16 MiB
        (17, BASIC_DATA,   MMOS_UNIQ,   1155072,  1159167, NO_LETTER, "MMOS"),    # 16 MiB
        (18, BASIC_DATA,   DATA_UNIQ,   1159168, last_lba, 0, "Data"),    # ~49.54 GiB
    ]
    for idx, tg, ug, s, e, a, nm in specs:
        ents[idx*ent_sz:(idx+1)*ent_sz] = make_entry(tg, ug, s, e, a, nm)
        print(f"  sda{idx+1:2d}: {nm:8s} LBA {s:8d}..{e:8d} ({(e-s+1)*BLK/1048576:8.2f} MiB) uniq={ug}")

    pe_crc = crc32(ents)

    pri_hdr = bytearray(hdr)
    struct.pack_into("<QII", pri_hdr, 72, 2, new_nents, ent_sz)
    struct.pack_into("<I", pri_hdr, 88, pe_crc)
    struct.pack_into("<I", pri_hdr, 16, 0)
    struct.pack_into("<I", pri_hdr, 16, crc32(pri_hdr[:hdr_sz]))
    args.out_pri.parent.mkdir(parents=True, exist_ok=True)
    args.out_pri.write_bytes(bytes(pri_hdr) + bytes(ents))

    bak_pe_lba = alt_lba - 1
    assert bak_pe_lba > last_lba
    bak_hdr = bytearray(hdr)
    struct.pack_into("<QQ", bak_hdr, 24, alt_lba, 1)
    struct.pack_into("<QII", bak_hdr, 72, bak_pe_lba, new_nents, ent_sz)
    struct.pack_into("<I", bak_hdr, 88, pe_crc)
    struct.pack_into("<I", bak_hdr, 16, 0)
    struct.pack_into("<I", bak_hdr, 16, crc32(bak_hdr[:hdr_sz]))
    args.out_bak.parent.mkdir(parents=True, exist_ok=True)
    args.out_bak.write_bytes(bytes(ents) + bytes(bak_hdr))
    print(f"Wrote {args.out_pri} ({args.out_pri.stat().st_size} B) and {args.out_bak} ({args.out_bak.stat().st_size} B, seek={bak_pe_lba})")
    print(f"Disk GUID: {HP_DISK}")

if __name__ == "__main__":
    main()
