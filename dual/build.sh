#!/usr/bin/env bash
# dual/build.sh [NA|NB|SL|SB|all]... — the two-chip build (FRANK Next: Omega,
# cycle-accurate) on frank-sdk; both halves run one clock. ../build.sh C2
# builds NA and SL (rev A), "B" NB and SB (rev B).
# Output: build/<board>-dual/<board>_frank-amiga-{master,slave}.uf2
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
[ -d "${PICO_SDK_PATH:-}" ] || PICO_SDK_PATH="$HOME/pico/pico-sdk"
export PICO_SDK_PATH
boards="${*:-NA SL}"
[ "$boards" = all ] && boards="NA SL NB SB"
[ "$boards" = B ] && boards="NB SB"
for B in $boards; do
    b=$(echo "$B" | tr A-Z a-z)
    D=../build/$b-dual
    [ -f "$D/build.ninja" ] || \
        cmake -S . -B "$D" -G Ninja -DCMAKE_BUILD_TYPE=Release -DFRANK_BOARD=$B > "$D.cmake.log" 2>&1 || \
        { cat "$D.cmake.log"; exit 1; }
    if ! cmake --build "$D" > "$D/build.log" 2>&1; then
        grep -E "error|FAILED|overflow|undefined" "$D/build.log" | head -40
        echo "build failed: $D/build.log" >&2; exit 1
    fi
    grep -E "RAM:|FLASH:" "$D/build.log" | tail -2 || true
    for e in "$D"/*.elf; do arm-none-eabi-size "$e" | tail -1 | awk -v e="$e" '{printf "%s: text %d  bss %d\n", e, $1, $3}'; done
done
