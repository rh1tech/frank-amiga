# frank-amiga — slave firmware (RP2350A, U6): 68000 + Agnus/Paula/CIA side.
#
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.13)

set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
set(PICO_BOARD_HEADER_DIRS ${REPO_ROOT}/common/boards CACHE PATH "" FORCE)
set(PICO_BOARD "frank_core2_slave" CACHE STRING "Pico board type" FORCE)

include(${REPO_ROOT}/common/frank.cmake)
include(${REPO_ROOT}/pico_sdk_import.cmake)
project(frank-amiga-slave C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_subdirectory(${REPO_ROOT}/common/link link)

set(OMEGA_DIR ${REPO_ROOT}/third_party/omega)
set(OMEGA_SOURCES
    ${OMEGA_DIR}/Audio.c
    ${OMEGA_DIR}/Blitter.c
    ${OMEGA_DIR}/Chipset.c
    ${OMEGA_DIR}/CIA.c
    ${OMEGA_DIR}/CPU.c
    ${OMEGA_DIR}/debug.c
    ${OMEGA_DIR}/DMA.c
    ${OMEGA_DIR}/Floppy.c
    ${OMEGA_DIR}/Expansion.c
    ${OMEGA_DIR}/Gayle.c
    ${OMEGA_DIR}/KickSmash.c
    ${OMEGA_DIR}/m68kcpu.c
    ${OMEGA_DIR}/m68kdasm.c
    ${OMEGA_DIR}/m68kopac.c
    ${OMEGA_DIR}/m68kopdm.c
    ${OMEGA_DIR}/m68kopnz.c
    ${OMEGA_DIR}/m68kops.c
)

add_executable(frank-amiga-slave
    src/main.c
    src/host_link.c
    src/link_pump.c
    src/upload.c
    src/hdf.c
    src/savestate.c
    src/cpu/m68k_loop.S
    src/cpu/m68k_asm.c
    ${REPO_ROOT}/common/amiga/Collision.c
    src/platform/Memory.c
    src/platform/MemoryBoot.c
    src/platform/Planar.c
    ${OMEGA_SOURCES}
    ${FRANK_PLATFORM_SOURCES}
)
# Platform headers (Memory.h, Host.h, board_config.h) must shadow anything
# of the same name; omega's own "../omega/X.h" includes resolve through
# ${OMEGA_DIR}.
target_include_directories(frank-amiga-slave PRIVATE
    src src/platform ${REPO_ROOT}/common/amiga ${OMEGA_DIR} ${FRANK_PLATFORM_DIR})
target_compile_definitions(frank-amiga-slave PRIVATE ${FRANK_DEFINITIONS}
    PICO_BUILD=1
    OMEGA_ENABLE_HDMI=1          # the direct (message ring) display path
    OMEGA_HDMI_AUDIO=0
    OMEGA_AUDIO_OUTPUT=1         # Paula line records, mixed on the master
    OMEGA_VIDEO_STANDARD=1       # PAL by default
    OMEGA_VIDEO_RUNTIME=1        # PAL or NTSC from the master (LINK_BOOT_NTSC)
    FRANK_TRACE_EXCEPTIONS=1     # Alert recorder (main.c)
    OMEGA_DYNAMIC_FIRST_LINE=1   # keep overscan bitplanes in 640x480's 240 rows
    OMEGA_ENABLE_SDCARD=0
    OMEGA_ENABLE_IDE=1           # Gayle IDE, the image on the master's card (src/hdf.c)
    OMEGA_ENABLE_FLASH_FLOPPY=0
    OMEGA_ENABLE_USB_HOST=0
    OMEGA_FAST_RAM=1             # Zorro II Fast RAM, offered on an A1200 only
    OMEGA_RTG=0
    OMEGA_REALTIME=0
    OMEGA_HOT_OPCODES_IN_RAM=1
    CHIP_SRAM_BANKS=4u           # four 64 KB chip RAM banks in SRAM (promoted)
    FRANK_PARALLEL=1             # 68000 on core 1, chipset on core 0 (parallel.h)
    FRANK_ASM_CPU=1              # the instruction loop in Thumb-2 (src/cpu/m68k_loop.S)
    ${FRANK_EXTRA_DEFS}
    OMEGA_CPU_SLICE_SLOTS=8
    RING_WORDS=7000u             # ~28 KB: core 1 fills it itself (host_link.c)
    PICO_STACK_SIZE=0x1000       # core 0: all of SCRATCH_Y
    PICO_CORE1_STACK_SIZE=0x1000 # core 1: all of SCRATCH_X
    PICO_HEAP_SIZE=0x100
)
target_compile_options(frank-amiga-slave PRIVATE
    -O3 -Wall -Wno-unused-function -Wno-unused-variable
    -Wno-implicit-fallthrough -Wno-unused-parameter)
target_link_libraries(frank-amiga-slave
    pico_stdlib pico_multicore hardware_clocks hardware_dma hardware_pio
    hardware_pll hardware_vreg hardware_watchdog link)

# Console on UART1 (J4).
pico_enable_stdio_uart(frank-amiga-slave 1)
pico_enable_stdio_usb(frank-amiga-slave 0)
# Hot code in SRAM (memmap_slave.ld + m68khot.h), cold Musashi handlers in
# flash, which leaves SRAM for chip RAM banks (MemoryBoot.c).
pico_set_linker_script(frank-amiga-slave ${CMAKE_CURRENT_LIST_DIR}/memmap_slave.ld)
pico_add_extra_outputs(frank-amiga-slave)
