#!/bin/bash
#
# release.sh - build the release images of frank-amiga: ./release.sh [A.BB]
#
# 504 MHz only. Every stable frank-sdk board with a picture (M1 M2 NA NB FZ
# FN Z0 PC AF OL), one chip, USB as the keyboard/mouse/pad host, in two
# outputs: hdmi (data islands: HDMI sound) and dvi (control periods only, for
# older DVI monitors; the sound on the board's analog output). The scan-out
# is the board's: HSTX on GPIO 12-19, PIO elsewhere (M1, Z0). Boards with a
# VGA ladder (M1, M2, PC) find it at boot, in either image. And the two-chip
# build for FRANK Next: rev A (NA master + SL slave), rev B (NB + SB). And
# composite (PAL or NTSC) on the M2's DAC ladder, an image of its own.
#
# Output: release/frank-amiga_<board>_<hdmi|dvi|composite>_504_A_BB.uf2
#         release/frank-amiga-next_<board>_<master|slave>_504_A_BB.uf2
#   A = major version, BB = minor version (zero-padded)
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# SPDX-License-Identifier: GPL-3.0-or-later

set -e
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
CYAN='\033[0;36m'
NC='\033[0m'

VERSION_FILE="version.txt"
if [[ $# -ge 1 ]]; then
    INPUT_VERSION="$1"
    [[ $# -ge 2 && ! "$1" == *"."* ]] && INPUT_VERSION="$1.$2"
else
    read -r LAST_MAJOR LAST_MINOR < "$VERSION_FILE" || { LAST_MAJOR=1; LAST_MINOR=0; }
    NEXT_MINOR=$((10#$LAST_MINOR + 1)); NEXT_MAJOR=$LAST_MAJOR
    if [[ $NEXT_MINOR -ge 100 ]]; then NEXT_MAJOR=$((NEXT_MAJOR + 1)); NEXT_MINOR=0; fi
    DEFAULT_VERSION="${NEXT_MAJOR}.$(printf '%02d' $NEXT_MINOR)"
    echo -e "Last version: ${YELLOW}${LAST_MAJOR}.$(printf '%02d' $((10#$LAST_MINOR)))${NC}"
    read -p "Enter version [default: $DEFAULT_VERSION]: " INPUT_VERSION
    INPUT_VERSION=${INPUT_VERSION:-$DEFAULT_VERSION}
fi
if [[ "$INPUT_VERSION" != *"."* ]]; then
    echo -e "${RED}Error: use MAJOR.MINOR (e.g. 1.01)${NC}"; exit 1
fi
MAJOR=$((10#${INPUT_VERSION%%.*}))
MINOR=$((10#${INPUT_VERSION##*.}))
if [[ $MAJOR -lt 1 || $MINOR -lt 0 || $MINOR -ge 100 ]]; then
    echo -e "${RED}Error: major >= 1, minor 0-99${NC}"; exit 1
fi
VERSION="${MAJOR}_$(printf '%02d' $MINOR)"
VERSION_DOT="${MAJOR}.$(printf '%02d' $MINOR)"
echo "$MAJOR $MINOR" > "$VERSION_FILE"
echo -e "${GREEN}Building release version: ${VERSION_DOT}${NC}"

RELEASE_DIR="$SCRIPT_DIR/release"
mkdir -p "$RELEASE_DIR"

# "BOARD OUTPUT": one chip at 504 MHz; "NEXT A|B": the two-chip pair.
CONFIGS=()
for b in M1 M2 NA NB FZ FN Z0 PC AF OL; do CONFIGS+=("$b hdmi"); done
for b in M1 M2 NA NB FZ FN Z0 PC AF OL; do CONFIGS+=("$b dvi"); done
CONFIGS+=("M2 composite")                # composite PAL / NTSC on the M2's DAC ladder
CONFIGS+=("NEXT A" "NEXT B")

BUILD_COUNT=0
FAILED=0
TOTAL=${#CONFIGS[@]}
for config in "${CONFIGS[@]}"; do
    read -r BOARD OUT <<< "$config"
    BUILD_COUNT=$((BUILD_COUNT + 1))
    echo ""
    echo -e "${CYAN}[$BUILD_COUNT/$TOTAL] $BOARD $OUT${NC}"
    if [[ "$BOARD" == NEXT ]]; then
        if [[ "$OUT" == A ]]; then PAIR="NA SL"; else PAIR="NB SB"; fi
        if OUTPUT=$(dual/build.sh $PAIR 2>&1); then
            for b in $PAIR; do
                lb=$(echo "$b" | tr A-Z a-z)
                for half in master slave; do
                    f="build/$lb-dual/${lb}_frank-amiga-$half.uf2"
                    [[ -f "$f" ]] || continue
                    cp "$f" "$RELEASE_DIR/frank-amiga-next_${lb}_${half}_504_${VERSION}.uf2"
                    echo -e "  ${GREEN}✓${NC} release/frank-amiga-next_${lb}_${half}_504_${VERSION}.uf2"
                done
            done
        else
            echo -e "  ${RED}✗ Build failed${NC}"; printf '%s\n' "$OUTPUT"; FAILED=$((FAILED + 1))
        fi
        continue
    fi
    if [[ "$OUT" == composite ]]; then OPTS=(-DAMIGA_COMPOSITE=ON); else OPTS=(-DAMIGA_OUTPUT="$OUT"); fi
    if OUTPUT=$(./build.sh "$BOARD" hid "${OPTS[@]}" 2>&1); then
        UF2=$(printf '%s\n' "$OUTPUT" | sed -n 's/^\(build\/.*\.uf2\): text .*/\1/p' | tail -1)
        if [[ -z "$UF2" || ! -f "$UF2" ]]; then
            echo -e "  ${RED}✗ No UF2 found${NC}"; printf '%s\n' "$OUTPUT"; FAILED=$((FAILED + 1)); continue
        fi
        lb=$(echo "$BOARD" | tr A-Z a-z)
        NAME="frank-amiga_${lb}_${OUT}_504_${VERSION}.uf2"
        cp "$UF2" "$RELEASE_DIR/$NAME"
        echo -e "  ${GREEN}✓${NC} release/$NAME"
    else
        echo -e "  ${RED}✗ Build failed${NC}"; printf '%s\n' "$OUTPUT"; FAILED=$((FAILED + 1))
    fi
done

echo ""
if [[ $FAILED -eq 0 ]]; then
    echo -e "${GREEN}Release ${VERSION_DOT}: all $BUILD_COUNT configurations built.${NC}"
else
    echo -e "${YELLOW}Release ${VERSION_DOT}: $((BUILD_COUNT - FAILED)) built, ${RED}$FAILED failed${NC}."
fi
ls -1 "$RELEASE_DIR"/frank-amiga*_${VERSION}.uf2 2>/dev/null | sed 's/^/  /'
[[ $FAILED -eq 0 ]] || exit 1
