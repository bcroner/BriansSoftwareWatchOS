#!/usr/bin/env bash
set -euo pipefail

mkdir -p build
SHARED_DIR="deps/BriansSoftwareNet"
if [ -d "../BriansSoftwareNet/src" ]; then
    SHARED_DIR="../BriansSoftwareNet"
fi

aarch64-elf-gcc -ffreestanding -fno-builtin -nostdlib \
    -Wl,--no-warn-rwx-segments \
    -Ikernel -I"$SHARED_DIR/include" \
    -T kernel/linker.ld \
    kernel/boot.S kernel/kernel.c \
    "$SHARED_DIR/drivers/ramfb.c" \
    "$SHARED_DIR/drivers/virtio_kbd.c" \
    "$SHARED_DIR/drivers/virtio_net.c" \
    "$SHARED_DIR/src/bs_net.c" \
    kernel/net.c ui/watch_shell.c \
    -o build/bwatchos.elf

aarch64-elf-objcopy -O binary build/bwatchos.elf build/bwatchos.bin
echo "Built build/bwatchos.elf and build/bwatchos.bin (using $SHARED_DIR)"
