#!/usr/bin/env bash
# native/build.sh — head-less desktop build of the Omega core (from
# fboldog/rp2350-amiga native/build.sh), for reference runs and screenshots.
#   VIDEO=PAL|NTSC (default PAL), HEADLESS=1 to skip SDL2.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=../build/native/omega-native
mkdir -p ../build/native
CC=${CC:-cc}
VIDEO=${VIDEO:-PAL}
case "$VIDEO" in PAL|pal) VD=1 ;; NTSC|ntsc) VD=0 ;; *) exit 2 ;; esac
SDL_FLAGS=""; SDL_LIBS=""; SDL_OBJ=""
if [ "${HEADLESS:-1}" != "1" ] && command -v sdl2-config >/dev/null; then
    SDL_FLAGS="-DHAVE_SDL2 $(sdl2-config --cflags)"; SDL_LIBS="$(sdl2-config --libs)"
    $CC -O2 -std=gnu11 -Inative -Icommon/amiga -Iomega -w $SDL_FLAGS \
        -DOMEGA_VIDEO_STANDARD=$VD -c -o ../build/native/display_sdl.o native/display_sdl.c
    SDL_OBJ=../build/native/display_sdl.o
fi
O=omega
# BOARD=1: the board's display path (native/board_native.c): the slave's
# message stream rendered by the master's Denise files, as on the board.
HOST_SRC="native/host_native.c native/Presentation.c"
BOARD_FLAGS=""
if [ "${BOARD:-0}" = "1" ]; then
    OUT=../build/native/omega-board
    SDL_FLAGS=""; SDL_LIBS=""; SDL_OBJ=""
    HOST_SRC="native/board_native.c slave/src/host_link.c master/src/denise/denise_c1.c master/src/denise/denise_frames.c"
    BOARD_FLAGS="-Inative/board -Islave/src -Imaster/src -Icommon -Icommon/link -I../frank-sdk/drivers/link -DLINK_MAGIC=0x41474D41u -DFRANK_LINK_FS=40 -DFRANK_NATIVE_BOARD=1 \
        -DOMEGA_ENABLE_HDMI=1 -DOMEGA_VIDEO_RUNTIME=1 -DOMEGA_DYNAMIC_FIRST_LINE=1 -DRING_WORDS=7000u"
fi
$CC -O2 -g -std=gnu11 -include native/sdl_shim.h $BOARD_FLAGS \
    -Inative -Icommon/amiga -Islave/src/platform -I$O -w \
    $SDL_FLAGS -DOMEGA_VIDEO_STANDARD=$VD -DP2_DEBUG_BLITS ${EXTRA_CFLAGS:-} \
    -o "$OUT" native/main_native.c $HOST_SRC native/memory_native.c \
    native/hdf_native.c native/kicksmash_native.c \
    slave/src/platform/Planar.c $SDL_OBJ \
    common/amiga/Collision.c $O/Audio.c $O/AudioMix.c $O/Blitter.c $O/Chipset.c $O/CIA.c $O/CPU.c \
    $O/debug.c $O/DMA.c $O/Floppy.c $O/Expansion.c $O/Gayle.c $O/Picasso2.c \
    $O/KickSmash.c $O/m68kcpu.c $O/m68kdasm.c $O/m68kopac.c $O/m68kopdm.c \
    $O/m68kopnz.c $O/m68kops.c $SDL_LIBS -lm
echo "built $OUT"
