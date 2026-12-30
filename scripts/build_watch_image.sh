#!/usr/bin/env bash
set -euo pipefail

mkdir -p build
aarch64-elf-gcc -ffreestanding -fno-builtin -nostdlib \
    -Wl,--no-warn-rwx-segments \
    -Ikernel -T kernel/linker.ld \
    kernel/boot.S kernel/kernel.c kernel/ramfb.c kernel/virtio_kbd.c \
    kernel/virtio_net.c kernel/net.c ui/watch_shell.c \
    -o build/bwatchos.elf

aarch64-elf-objcopy -O binary build/bwatchos.elf build/bwatchos.bin
echo "Built build/bwatchos.elf and build/bwatchos.bin"
