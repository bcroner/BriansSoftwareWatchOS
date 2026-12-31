#!/usr/bin/env bash
# Boots the watch in a QEMU window. Extra arguments go to QEMU.
# The companion port is forwarded from this computer only (127.0.0.1:5555).
set -euo pipefail
cd "$(dirname "$0")/.."
[[ -f build/bwatchos.bin ]] || ./scripts/build_watch_image.sh
exec qemu-system-aarch64 -M virt,gic-version=2 -cpu cortex-a53 -m 128M \
    -kernel build/bwatchos.bin \
    -device ramfb \
    -device virtio-keyboard-device \
    -netdev "user,id=n0,hostfwd=udp:127.0.0.1:${BWATCH_PORT:-5555}-:5555" \
    -device virtio-net-device,netdev=n0 \
    -serial mon:stdio "$@"
