#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
output="${1:-op3batt.sys}"

BUILD_TMP="$(mktemp -d)"
trap 'rm -rf "$BUILD_TMP"' EXIT

# Generate local ARM32 import libraries from clean text .def files
llvm-dlltool -m arm -d ../common/battc.def    -l "$BUILD_TMP/battc.lib"
llvm-dlltool -m arm -d ../common/ntoskrnl.def -l "$BUILD_TMP/ntoskrnl.lib"
llvm-dlltool -m arm -d ../common/hal.def      -l "$BUILD_TMP/hal.lib"

clang --target=thumbv7-pc-windows-msvc -mcpu=cortex-a15 -O2 -falign-functions=16 -ffreestanding -fno-builtin \
  -fno-stack-protector -mno-implicit-float -Wall -Wextra -Werror \
  -c op3batt.c -o "$BUILD_TMP/op3batt.obj"

lld-link /machine:arm /subsystem:native,10.00 /driver /driver:wdm /entry:DriverEntry \
  /nodefaultlib /base:0x10000 /align:0x1000 /filealign:0x1000 \
  /timestamp:1798243200 /tsaware:no /largeaddressaware /release \
  "/out:$output" "$BUILD_TMP/op3batt.obj" \
  "$BUILD_TMP/ntoskrnl.lib" "$BUILD_TMP/hal.lib" "$BUILD_TMP/battc.lib"

python3 - "$output" <<'PY'
import struct
import sys
from pathlib import Path

p = Path(sys.argv[1])
b = bytearray(p.read_bytes())
pe_off = struct.unpack_from("<I", b, 0x3C)[0]
nsec = struct.unpack_from("<H", b, pe_off + 6)[0]
opt_sz = struct.unpack_from("<H", b, pe_off + 20)[0]
sec_off = pe_off + 24 + opt_sz
for i in range(nsec):
    o = sec_off + i * 40
    name = b[o:o+8].rstrip(b"\0")
    if name in (b".text", b".rdata", b".data"):
        ch = struct.unpack_from("<I", b, o + 36)[0]
        struct.pack_into("<I", b, o + 36, ch | 0x08000000)  # IMAGE_SCN_MEM_NOT_PAGED

# Recompute PE CheckSum at pe_off + 24 + 64
csum_off = pe_off + 24 + 64
struct.pack_into("<I", b, csum_off, 0)
s = 0
for i in range(0, len(b), 2):
    w = b[i] | ((b[i+1] if i+1 < len(b) else 0) << 8)
    s += w
    s = (s & 0xFFFF) + (s >> 16)
s = (s & 0xFFFF) + (s >> 16)
struct.pack_into("<I", b, csum_off, s + len(b))
p.write_bytes(b)
print(f"Patched NOT_PAGED + CheckSum=0x{s + len(b):08x} on {p} ({len(b)} bytes)")
PY
ls -la -- "$output"
