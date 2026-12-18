#
# frank-amiga — Amiga 500 / 500+ / 600 / 1200 / CD32 emulator for RP2350, on frank-sdk
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# ./build.sh [BOARD] [cmake options]
#
# One chip: every frank-sdk board with a picture and 8 MB of PSRAM
# (M1 M2 NA NB FZ FN Z0 PC OL AF), at 504 MHz only. The emulation
# core is pico-amiga's (src/amiga, Musashi in src/musashi: drewpo28/pico-amiga,
# GPL-3.0), the board code frank-sdk's (the frank-sdk submodule): clocks,
# PSRAM, the console, recovery, the microSD, USB, PS/2, NES pads, the analog
# sound outputs. The HDMI/VGA scan-outs stay pico-amiga's own: they show its
# per-row framebuffer (direct 12-bit, hires and interlaced rows) at 50 Hz and
# carry the sound in HDMI's data islands.
#
# Two chips (FRANK Core 2, FRANK Next rev A): the cycle-accurate build in dual/
# (Omega: the 68000 and Agnus on the slave, Denise and the I/O on the master),
# ./build.sh C2 builds both halves.
#
cmake_minimum_required(VERSION 3.19)

set(AMIGA_BOARDS M1 M2 NA NB FZ FN Z0 PC OL AF)
set(FRANK_BOARD "M2" CACHE STRING "Board: ${AMIGA_BOARDS}")
string(TOUPPER "${FRANK_BOARD}" FRANK_BOARD)
if(FRANK_BOARD STREQUAL "NX")
    set(FRANK_BOARD NA CACHE STRING "Board: ${AMIGA_BOARDS}" FORCE)
endif()
if(NOT FRANK_BOARD IN_LIST AMIGA_BOARDS)
    message(FATAL_ERROR "frank-amiga: FRANK_BOARD must be one of ${AMIGA_BOARDS} (the two-chip build: dual/)")
endif()

# The USB ports (frank-c64's). Where the native port is the only USB host
# (M1, M2, PC, NA, NB, TW, OL) it stays the keyboard/gamepad host: no console
# on M1/M2/PC (their UART0 pins are the PS/2 mouse's), the UART on NA/NB/TW/OL.
# A bench build takes -DFRANK_CONSOLE=usb (build.sh's default): the native
# port is then the console, PS/2 and NES pads the input. The Z0 hosts on both
# its sockets, native and PIO-USB: PIO-USB's code in SRAM (~18 KB) fits beside
# the PIO scan-out with the copper mirror at one 4 KB window (amiga_core
# below). FN, FZ, AF keep the SDK's choice: the console on the native port,
# the host on PIO-USB.
if(NOT DEFINED FRANK_CONSOLE)
    if(FRANK_BOARD MATCHES "^(M1|M2|PC|Z0)$")
        set(FRANK_CONSOLE none CACHE STRING "Console: usb, uart or none")
    elseif(FRANK_BOARD MATCHES "^(NA|NB|TW|OL)$")
        set(FRANK_CONSOLE uart CACHE STRING "Console: usb, uart or none")
    endif()
endif()
if(NOT DEFINED FRANK_USB_HOST AND FRANK_BOARD MATCHES "^(M1|M2|PC|Z0|NA|NB|TW|OL)$")
    if(FRANK_CONSOLE STREQUAL "usb")
        set(FRANK_USB_HOST none CACHE STRING "USB host: native, pio or none")
    elseif(FRANK_BOARD STREQUAL "Z0")
        # both its USB-C sockets: the native one and the one marked PIO-USB
        set(FRANK_USB_HOST both CACHE STRING "USB host: native, pio, both or none")
    else()
        set(FRANK_USB_HOST native CACHE STRING "USB host: native, pio or none")
    endif()
endif()

if(NOT FRANK_SDK)
    set(FRANK_SDK ${CMAKE_CURRENT_LIST_DIR}/frank-sdk)
endif()
include(${FRANK_SDK}/cmake/board.cmake)
if(FRANK_BOARD_VIDEO_BACKEND STREQUAL "")
    message(FATAL_ERROR "frank-amiga: ${FRANK_BOARD} has no video output")
endif()
# One clock: 504 MHz (the board files' tuned PSRAM and flash timing; the
# emulation needs it). Nothing else is built or released.
if(DEFINED FRANK_CPU_MHZ AND NOT FRANK_CPU_MHZ EQUAL 504)
    message(FATAL_ERROR "frank-amiga: 504 MHz only (FRANK_CPU_MHZ=${FRANK_CPU_MHZ})")
endif()
# The PSRAM at 126 MHz (504 / 4) on every board: within the APS6404L's 133 MHz.
# The M2's board file has 168 (504 / 3, frank-war2's), which not every chip
# reads right; the flash stays at the board's own (126 on the M2 and Z0, 63
# elsewhere).  -DAMIGA_PSRAM_MHZ=168 for the board's.
set(AMIGA_PSRAM_MHZ 126 CACHE STRING "PSRAM clock limit, MHz (the divider from 504 rounds up)")
# The output: hdmi (data islands: HDMI sound, InfoFrames) or dvi (control
# periods only, for older DVI monitors; the sound on the board's analog
# output). The scan-out: HSTX where the display is on GPIO 12-19, PIO
# otherwise, or PIO on an HSTX board too with -DFRANK_HDMI_BACKEND=pio.
set(AMIGA_OUTPUT "hdmi" CACHE STRING "Output: hdmi or dvi")
set_property(CACHE AMIGA_OUTPUT PROPERTY STRINGS hdmi dvi)
if(NOT AMIGA_OUTPUT MATCHES "^(hdmi|dvi)$")
    message(FATAL_ERROR "frank-amiga: AMIGA_OUTPUT must be hdmi or dvi")
endif()
if(FRANK_BOARD_VIDEO_BACKEND STREQUAL "pio" OR FRANK_HDMI_BACKEND STREQUAL "pio")
    set(AMIGA_VIDEO_PIO ON)
else()
    set(AMIGA_VIDEO_PIO OFF)
endif()
set(AMIGA_IMAGE frank-amiga_${AMIGA_OUTPUT})
if(AMIGA_VIDEO_PIO AND NOT FRANK_BOARD_VIDEO_BACKEND STREQUAL "pio")
    set(AMIGA_IMAGE ${AMIGA_IMAGE}-pio)     # PIO on a board whose own back-end is HSTX
endif()

include(${FRANK_SDK}/pico_sdk_import.cmake)
project(frank-amiga C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()
add_subdirectory(${FRANK_SDK} frank-sdk)

# version.txt: "MAJOR MINOR" (release.sh writes it), shown as MAJOR.MM
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/version.txt _ver LIMIT_COUNT 1)
# a build directory configured before a bump picks the new number up
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/version.txt)
string(REGEX MATCHALL "[0-9]+" _ver "${_ver}")
list(GET _ver 0 _maj)
list(LENGTH _ver _n)
if(_n GREATER 1)
    list(GET _ver 1 _min)
else()
    set(_min 0)
endif()
math(EXPR _min "${_min}" OUTPUT_FORMAT DECIMAL)
if(_min LESS 10)
    set(_min "0${_min}")
endif()
set(AMIGA_VERSION "${_maj}.${_min}")

# ---- the emulation core: pico-amiga's src/amiga and Musashi ----
set(ROOT ${CMAKE_CURRENT_LIST_DIR})
add_library(amiga_core STATIC
    src/amiga/akiko.c src/amiga/amiga.c src/amiga/blitter.c src/amiga/cia.c
    src/amiga/copper.c src/amiga/custom.c src/amiga/denise.c src/amiga/fb.c
    src/amiga/floppy.c src/amiga/gayle.c src/amiga/ide.c src/amiga/idle.c
    src/amiga/mem.c src/amiga/paula.c src/amiga/rtc.c src/amiga/state.c
    src/musashi/m68kcpu.c src/musashi/gen/m68kops.c src/musashi/gen/m68kops_020.c
    src/musashi/softfloat/softfloat.c
)
# PIO HDMI and PIO-USB together (the Z0) leave no room for the copper list
# mirror's two 12 KB windows in SRAM: one of 4 KB (amiga_int.h). PIO HDMI
# alone (M1): two of 8 KB, the line builder's encoder being in SRAM since 2.03.
if(AMIGA_VIDEO_PIO AND FRANK_USB_HOST MATCHES "^(pio|both)$")
    target_compile_definitions(amiga_core PUBLIC COP_MIR_N=1 COP_MIR_SIZE=4096)
elseif(AMIGA_VIDEO_PIO)
    target_compile_definitions(amiga_core PUBLIC COP_MIR_SIZE=8192)
endif()
target_include_directories(amiga_core PUBLIC src/amiga src/musashi src/musashi/gen)
set_source_files_properties(
    src/musashi/m68kcpu.c src/musashi/gen/m68kops.c src/musashi/gen/m68kops_020.c
    src/musashi/softfloat/softfloat.c
    PROPERTIES COMPILE_OPTIONS "-w")
target_compile_options(amiga_core PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
target_compile_definitions(amiga_core PRIVATE
    AMIGA_FETCH_WINDOW=1
    # the CPU's memory callbacks and the hot paths in SRAM (crt0 copies .time_critical.*)
    "AMIGA_HOT=__attribute__((section(\".time_critical.amiga\")))"
    AMIGA_OVL=1                    # Musashi's two hot handler sets share one SRAM window (amiga_ld)
    AMIGA_PROF_CYCCNT=0xE0001004u)
target_link_libraries(amiga_core PUBLIC pico_platform_headers)

# ---- the firmware ----
add_executable(frank-amiga
    src/fw/main.c
    src/fw/board.c
    src/fw/config.cpp
    src/fw/settings.cpp
    src/fw/console_cmds.cpp
    src/fw/console_upload.c
    src/fw/input.cpp
    src/fw/audio_out.c
    src/fw/hdmi_audio.c
    src/fw/video.c
    src/fw/video_modes.c
    src/fw/machine.cpp
    src/fw/snapshot.cpp
    src/fw/dms.c
    src/fw/lha.c
    src/fw/ffs.c
    src/fw/whdboot.c
    src/fw/cdimage.c
    src/fw/roms.c
    src/fw/perf_log.c
    src/fw/flux.c src/flux/ipf.c src/flux/scp.c
    # the menus: frank-nes's (src/fw/menu: 640x480 in 256 colours, Inter, shown
    # through the framebuffer's rows), over this build's settings tree and file
    # actions (src/fw/ui); Topaz (src/ui/ui_font.c) for the logo and the meter.
    # The two-chip build keeps the Workbench-style menus of src/ui.
    src/fw/menu/gfx.c src/fw/menu/fonts.c src/fw/menu/palette.c src/fw/menu/pixfont.c
    src/fw/menu/theme.c src/fw/menu/ui_core.c src/fw/menu/ui_hal_amiga.c
    src/fw/menu/page.c src/fw/menu/dialog.c src/fw/menu/settings.c src/fw/menu/browser.c
    src/fw/menu/welcome.c src/fw/menu/menu.c
    src/ui/ui_font.c
    src/fw/ui/ui_tree.cpp src/fw/ui/host.cpp src/fw/ui/stats.c
)
target_include_directories(frank-amiga PRIVATE src/fw src/fw/ui src/fw/menu src/ui src/flux)
# a menu list's rows (src/ui/ui_model.h): a page of a card's folder (ui_tree.cpp browse_build)
target_compile_definitions(frank-amiga PRIVATE UI_DYN_MAX_ROWS=100)
string(TOLOWER "${FRANK_BOARD}" AMIGA_BOARD_TAG)
target_compile_definitions(frank-amiga PRIVATE
    FW_NAME="frank-amiga" FW_VERSION="${AMIGA_VERSION}" PORT_VERSION="${AMIGA_VERSION}"
    CONFIG_BOARD_TAG="${AMIGA_BOARD_TAG}"
    FRANK_AUDIO_RING=1024
    FF_USE_EXPAND=1               # the WHDLoad builder makes its image contiguous (machine.cpp)
    # the IPF / SCP decoders' work areas (src/fw/flux.c), not the master's PSRAM map
    IPF_SCRATCH_SYM=flux_scratch SCP_FLUX_SYM=flux_buffer
    PICO_CORE1_STACK_SIZE=0x1000  # core 1 (scan-out, Denise) on all of SCRATCH_X, as pico-amiga
    FRANK_CORE1_STACK=256)        # frank_launch_core1()'s: not used
target_compile_options(frank-amiga PRIVATE -Wall -Wno-unused-parameter -Wno-missing-field-initializers)

# The scan-out (AMIGA_VIDEO_PIO above), and the DVI build's.
if(AMIGA_VIDEO_PIO)
    target_sources(frank-amiga PRIVATE src/fw/video_pio.c)
    target_compile_definitions(frank-amiga PRIVATE VIDEO_PIO=1)
    pico_generate_pio_header(frank-amiga ${CMAKE_CURRENT_LIST_DIR}/src/fw/tmds.pio)
else()
    target_sources(frank-amiga PRIVATE src/fw/video_hstx.c)
endif()
if(AMIGA_OUTPUT STREQUAL "dvi")
    target_compile_definitions(frank-amiga PRIVATE AMIGA_DVI=1)
endif()
# Composite PAL (an experiment, the M2's DAC ladder): frank-sdk's tv-software
# encoder in place of the HDMI scan-out (video_composite.c); no HDMI sound, no
# VGA probe (the ladder is on the same pins)
option(AMIGA_COMPOSITE "Composite PAL instead of HDMI (M2)" OFF)
if(AMIGA_COMPOSITE)
    get_target_property(_src frank-amiga SOURCES)
    list(FILTER _src EXCLUDE REGEX "video_(hstx|pio)\\.c$")
    set_target_properties(frank-amiga PROPERTIES SOURCES "${_src}")
    target_sources(frank-amiga PRIVATE src/fw/video_composite.c
        ${FRANK_SDK}/drivers/video/composite/tv-software.c)
    target_include_directories(frank-amiga PRIVATE ${FRANK_SDK}/drivers/video/composite)
    set_source_files_properties(${FRANK_SDK}/drivers/video/composite/tv-software.c PROPERTIES
        COMPILE_OPTIONS "-Wno-incompatible-pointer-types;-Wno-unused-variable;-Wno-unused-function")
    target_compile_definitions(frank-amiga PRIVATE AMIGA_COMPOSITE=1 AMIGA_DVI=1 TV_BASE_PIN=${FRANK_BOARD_VGA_BASE})
    set(AMIGA_IMAGE frank-amiga_composite)
endif()
# The video mode a card without settings starts in (video_modes.h VM_*):
# 3 = 720x576 at 50 Hz, 0 = 640x480 at 60 Hz.
set(AMIGA_DEFAULT_VMODE 3 CACHE STRING "Video mode without settings: 3 720x576@50, 0 640x480@60")
target_compile_definitions(frank-amiga PRIVATE AMIGA_DEFAULT_VMODE=${AMIGA_DEFAULT_VMODE})
# frank-sdk's PSRAM set-up (platform/psram.c, compiled in this target): the
# limit, and the read delay its rule gives at 504 / 4 (the board's tuned one is
# for its own clock)
target_compile_definitions(frank-amiga PRIVATE FRANK_PSRAM_MHZ=${AMIGA_PSRAM_MHZ} FRANK_PSRAM_RXDELAY=5)
if(DEFINED AMIGA_VIDEO_PIO_INDEX)
    target_compile_definitions(frank-amiga PRIVATE AMIGA_VIDEO_PIO_INDEX=${AMIGA_VIDEO_PIO_INDEX})
endif()
option(AMIGA_VGA "Detect a VGA ladder on the display pins at boot (boards that have one)" ON)
if(AMIGA_VGA AND NOT AMIGA_COMPOSITE AND NOT FRANK_BOARD_VGA_BASE STREQUAL "")
    target_sources(frank-amiga PRIVATE src/fw/video_vga.c)
    target_compile_definitions(frank-amiga PRIVATE AMIGA_HAVE_VGA=1)
endif()

# Kickstarts linked into the firmware from ROMS_DIR (never committed: they are
# Commodore's); none there, the firmware boots any ROM file from the card.
include(src/fw/roms.cmake)
amiga_builtin_roms(frank-amiga)

target_link_libraries(frank-amiga
    amiga_core
    frank_storage frank_input frank_audio
    pico_stdlib pico_multicore
    hardware_clocks hardware_dma hardware_pwm hardware_vreg hardware_pio hardware_adc
    hardware_flash hardware_exception
)
frank_firmware(frank-amiga NAME ${AMIGA_IMAGE})
message(STATUS "frank-amiga ${AMIGA_VERSION}: ${FRANK_BOARD}, ${AMIGA_IMAGE}, 504 MHz, console ${FRANK_CONSOLE}")

# The linker script: frank-sdk's, with Musashi's hot handler overlay after .bss
# (both CPUs' sets in one SRAM window, board_load_cpu_overlay), and on the PIO
# scan-out its 64 KB-aligned entry window first in RAM. The main stack: 8 KB at
# the top of main RAM, or on the PIO scan-out (34 KB of entry window, no SRAM to
# spare) SCRATCH_Y's 4 KB, as pico-amiga ran it everywhere.
file(READ ${FRANK_SDK}/ld/memmap_frank.ld _ld)
if(AMIGA_VIDEO_PIO)
    string(REPLACE "LENGTH = 512k - 32k" "LENGTH = 512k" _ld "${_ld}")
    string(REPLACE "STACK_RAM(rwx) : ORIGIN = 0x20078000, LENGTH = 32k - 256" "STACK_RAM(rwx) : ORIGIN = 0x20081000, LENGTH = 4k" _ld "${_ld}")
    string(REPLACE "SCRATCH_Y(rwx) : ORIGIN = 0x20081000, LENGTH = 4k" "SCRATCH_Y(rwx) : ORIGIN = 0x20081000, LENGTH = 0" _ld "${_ld}")
else()
    string(REPLACE "LENGTH = 512k - 32k" "LENGTH = 512k - 8k" _ld "${_ld}")
    string(REPLACE "ORIGIN = 0x20078000, LENGTH = 32k - 256" "ORIGIN = 0x2007E000, LENGTH = 8k - 256" _ld "${_ld}")
endif()
file(READ ${CMAKE_CURRENT_LIST_DIR}/src/fw/ld/m68k_overlay.ld _ovl)
set(_heap "    .heap (NOLOAD):\n")
string(FIND "${_ld}" "${_heap}" _at)
if(_at LESS 0)
    message(FATAL_ERROR "frank-amiga: frank-sdk's memmap_frank.ld no longer has its .heap section")
endif()
string(REPLACE "${_heap}" "${_ovl}\n${_heap}" _ld "${_ld}")
if(AMIGA_VIDEO_PIO)
    set(_vt "    .ram_vector_table (NOLOAD): {\n        *(.ram_vector_table)\n    } > RAM\n")
    string(FIND "${_ld}" "${_vt}" _at)
    if(_at LESS 0)
        message(FATAL_ERROR "frank-amiga: frank-sdk's memmap_frank.ld no longer has its .ram_vector_table")
    endif()
    string(REPLACE "${_vt}" "    .hdmi_lut (NOLOAD): {\n        . = ALIGN(65536);\n        *(.bss.hdmi_lut_window)\n        . = ALIGN(4);\n    } > RAM\n    .ram_vector_table (NOLOAD): {\n        . = ALIGN(512);\n        *(.ram_vector_table)\n    } > RAM\n" _ld "${_ld}")
endif()
set(_out ${CMAKE_CURRENT_BINARY_DIR}/frank-amiga_memmap.ld)
file(WRITE ${_out} "${_ld}")
pico_set_linker_script(frank-amiga ${_out})
set_property(TARGET frank-amiga APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/src/fw/ld/m68k_overlay.ld)
