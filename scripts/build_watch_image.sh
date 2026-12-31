#!/usr/bin/env bash
# Builds build/bwatchos.elf and build/bwatchos.bin.
# Set CROSS_COMPILE to force a toolchain prefix, e.g. CROSS_COMPILE=aarch64-elf-
# EXTRA_CFLAGS is appended to the compiler flags (CI passes -Werror).
set -euo pipefail
cd "$(dirname "$0")/.."

# A BriansSoftwareNet checkout next to this repo wins over the pinned submodule.
# Set SHARED_DIR to choose one explicitly.
if [[ -z "${SHARED_DIR:-}" ]]; then
    SHARED_DIR=deps/BriansSoftwareNet
    if [[ -d ../BriansSoftwareNet/src ]]; then
        SHARED_DIR=../BriansSoftwareNet
    elif [[ ! -f $SHARED_DIR/src/bs_net.c ]]; then
        git submodule update --init "$SHARED_DIR"
    fi
fi

if [[ -z "${CROSS_COMPILE:-}" ]]; then
    for prefix in aarch64-elf- aarch64-none-elf- aarch64-linux-gnu-; do
        if command -v "${prefix}gcc" >/dev/null; then CROSS_COMPILE=$prefix; break; fi
    done
fi
if [[ -z "${CROSS_COMPILE:-}" ]]; then
    echo "No ARM64 compiler found." >&2
    echo "  macOS:  brew install aarch64-elf-gcc" >&2
    echo "  Ubuntu: sudo apt install gcc-aarch64-linux-gnu" >&2
    exit 1
fi

mkdir -p build
# The MMU is off, so RAM is Device memory: unaligned access faults, hence
# -mstrict-align. FP/SIMD is never enabled, hence -mgeneral-regs-only.
"${CROSS_COMPILE}gcc" -std=gnu17 -O2 -g -Wall -Wextra ${EXTRA_CFLAGS:-} \
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie \
    -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
    -mstrict-align -mgeneral-regs-only \
    -Ikernel -Iui -I"$SHARED_DIR/include" \
    -nostdlib -static -no-pie -T kernel/linker.ld \
    -Wl,--no-warn-rwx-segments -Wl,--build-id=none \
    kernel/boot.S kernel/kernel.c kernel/platform.c kernel/libc.c \
    kernel/timeutil.c kernel/ramfb.c ui/companion.c ui/tv_remote.c \
    ui/vision_link.c link/bs_link.c ui/watch_shell.c \
    "$SHARED_DIR/drivers/virtio_kbd.c" "$SHARED_DIR/drivers/virtio_net.c" \
    "$SHARED_DIR/src/bs_net.c" \
    -o build/bwatchos.elf

"${CROSS_COMPILE}objcopy" -O binary build/bwatchos.elf build/bwatchos.bin
echo "Built build/bwatchos.elf and build/bwatchos.bin (${CROSS_COMPILE}gcc, $SHARED_DIR)"
