#!/bin/bash
# frank-amiga — flash a board with nobody at it: ./flash.sh [BOARD] [image.uf2]
# ~BOOT~ over the board's USB CDC console, picotool load -v -x by serial, verify;
# the debug probe's reboot-to-BOOTSEL only when the console never answers.
# Boards and serials: ~/.config/frank/bench.yaml (frank-sdk/docs/bench.md),
# where BOARD is the bench's name for it (e.g. PGA, an M2). Without an entry
# there, picotool with the board in BOOTSEL.
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")"
BOARD=$(echo "${1:-M2}" | tr a-z A-Z)
b=$(echo "$BOARD" | tr A-Z a-z)
IMG=${2:-$(ls -t build/*/*_frank-amiga*.uf2 2>/dev/null | head -1)}
[ -f "$IMG" ] || { echo "no image: ./build.sh" >&2; exit 1; }
FRANK=${FRANK:-$(ls -d frank-sdk/mcp/.venv/bin/frank ../frank-sdk/mcp/.venv/bin/frank 2>/dev/null | head -1)}
if [ -n "$FRANK" ] && [ -x "$FRANK" ] && "$FRANK" status 2>/dev/null | grep -q "\"$BOARD\""; then
    exec "$FRANK" flash "$BOARD" "$IMG"
fi
echo "Flashing: $IMG"
picotool load -v -x -f "$IMG"
