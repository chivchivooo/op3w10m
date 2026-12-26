#!/bin/bash
# Build the code that patch_qcipcrouter.py adds to qcipcrouter8996.sys.
set -euo pipefail
cd "$(dirname "$0")"
output="$(realpath -m "${1:-prox_hook.bin}")"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
FLAGS=(--target=thumbv7a-none-eabi -mcpu=cortex-a15 -mthumb -mfloat-abi=soft)
clang "${FLAGS[@]}" -Os -ffreestanding -fno-builtin -fno-stack-protector -mno-unaligned-access \
  -Wall -Wextra -Werror -c prox_hook.c -o "$T/hook.o"
clang "${FLAGS[@]}" -c prox_entry.S -o "$T/entry.o"
ld.lld -e _prox_vec_reg_server -T prox.ld -o "$T/hook.elf" "$T/entry.o" "$T/hook.o"
llvm-objcopy -O binary "$T/hook.elf" "$output"
sha256sum "$output"
