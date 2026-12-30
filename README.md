# BriansSoftwareWatchOS

Clean-room, GNU AGPL-3.0-or-later wearable operating system and watch shell for ARM64 hardware and QEMU emulation.

## Build & Boot (QEMU)
```bash
./scripts/build_watch_image.sh
qemu-system-aarch64 -M virt -cpu cortex-a53 -m 128M -nographic -kernel build/bwatchos.bin
```
