#!/bin/bash
# frank-amiga — build for one board: ./build.sh [BOARD] [hid] [cmake options...]
#   BOARD: M1 M2 NA NB FZ FN Z0 PC OL AF (one chip, pico-amiga's core); default M2
#          C2: the two-chip build of dual/ on FRANK Next rev A (NA master + SL slave),
#          C2B: on rev B (NB + SB); SL / SB: one slave
#   default: the bench build, the USB CDC console on the native USB (~BOOT~,
#            ~C help~; no USB input where the native port is the only host)
#   hid:     the release build, USB is the keyboard/gamepad host
#   e.g. ./build.sh M2 hid
#        ./build.sh M2 -DROMS_DIR=~/amiga-roms   (Kickstarts built in)
#        ./build.sh M2 hid -DAMIGA_OUTPUT=dvi          (the DVI build)
#        ./build.sh M2 hid -DFRANK_HDMI_BACKEND=pio    (PIO HDMI on an HSTX board)
# Output: build/<board>[-hid][-<option=value>...]/<board>_frank-amiga_<hdmi|dvi>[-pio].uf2
# FRANK_SDK=<dir> builds against another frank-sdk checkout than ./frank-sdk.
# CLEAN=1 starts the build directory over.
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
# The shell may export a stale PICO_SDK_PATH; use it only if it exists.
[ -d "${PICO_SDK_PATH:-}" ] || PICO_SDK_PATH="$HOME/pico/pico-sdk"
export PICO_SDK_PATH
BOARD=M2
case "${1:-}" in
    hid) ;;
    [A-Za-z][A-Za-z0-9]|[A-Za-z][A-Za-z0-9][A-Za-z0-9]) BOARD=$(echo "$1" | tr a-z A-Z); shift ;;
esac
# the two-chip build (dual/): C2 = FRANK Next rev A (NA master + SL slave),
# C2B = rev B (NB + SB); dual/build.sh takes the boards one by one too
case "$BOARD" in
    C2) exec dual/build.sh NA SL ;;
    C2B) exec dual/build.sh NB SB ;;
    SL|SB) exec dual/build.sh "$BOARD" ;;
esac
HID=0
if [ "${1:-}" = hid ]; then HID=1; shift; fi
b=$(echo "$BOARD" | tr A-Z a-z)
# a directory per variant: the board, hid, and the values of the options given
DIR=build/$b
[ $HID = 1 ] && DIR=$DIR-hid
for a in "$@"; do
    case "$a" in -D*=*) n=${a#-D}; n=${n%%=*}; n=${n#AMIGA_}; n=${n#FRANK_}; v=${a#*=}; v=${v##*/}
        DIR=$DIR-$(echo "$n=$v" | tr A-Z a-z | tr -c 'a-z0-9=\n' _) ;; esac
done
CONSOLE=()
[ $HID = 0 ] && CONSOLE=(-DFRANK_CONSOLE=usb)
mkdir -p build
[ -n "${CLEAN:-}" ] && rm -rf "$DIR"
[ -f $DIR/build.ninja ] || \
    cmake -S . -B $DIR -G Ninja -DCMAKE_BUILD_TYPE=Release -DFRANK_BOARD=$BOARD \
        ${FRANK_SDK:+-DFRANK_SDK=$FRANK_SDK} ${CONSOLE[@]+"${CONSOLE[@]}"} "$@" > $DIR.cmake.log 2>&1 || \
    { cat $DIR.cmake.log; exit 1; }
if ! cmake --build $DIR > $DIR/build.log 2>&1; then
    grep -E "error|FAILED|overflow|undefined" $DIR/build.log | grep -v "^/opt\|^/Applications" | head -40
    echo "build failed: $DIR/build.log" >&2; exit 1
fi
grep -E "RAM:|SCRATCH|FLASH:|PSRAM:" $DIR/build.log | tail -6 || true
elf=$(ls -t $DIR/${b}_frank-amiga*.elf | head -1)
test -f "$elf"
arm-none-eabi-size "$elf" | tail -1 | \
    awk -v e="${elf%.elf}.uf2" '{printf "%s: text %d  data %d  bss %d\n", e, $1, $2, $3}'
