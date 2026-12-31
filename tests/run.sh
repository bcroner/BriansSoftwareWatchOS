#!/usr/bin/env bash
# Host unit tests, then the QEMU boot test (about two minutes).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
"${HOSTCC:-cc}" -Wall -Wextra -fsanitize=address,undefined \
    tests/test_units.c kernel/timeutil.c ui/companion.c -o build/test_units
./build/test_units
python3 tests/test_boot.py "$@"
