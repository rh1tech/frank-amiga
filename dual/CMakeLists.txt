#
# frank-amiga, two chips — the cycle-accurate build on frank-sdk
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# dual/build.sh NA | NB | SL | SB (./build.sh C2 builds NA and SL)
#
# Omega (Matt Parsons, via fboldog/rp2350-amiga, MPL-2.0) split over FRANK
# Next's two RP2350s:
#   slave  (SL: Next rev A, SB: rev B)  the 68000 / 68EC020 on core 1, Agnus
#          (copper, blitter, disk DMA), the CIAs and Paula's timing on core 0,
#          chip RAM in PSRAM, the video and sound sent to the master over the link;
#   master (NA, NB)  Denise (the pixels, from the slave's stream) on its own
#          HSTX scan-out, the sound, the microSD, the USB keyboard/mouse/pads,
#          the menus, the console.
# Both halves run one clk_sys (504 MHz): the link's receive PIO is timed against
# the other side's byte period. The board code is frank-sdk's: clocks, PSRAM,
# console, recovery, the link, and on the master the card, the input and the
# sound outputs.
#
cmake_minimum_required(VERSION 3.19)

set(DUAL_BOARDS NA NB SL SB)
set(FRANK_BOARD "NA" CACHE STRING "Board: ${DUAL_BOARDS}")
string(TOUPPER "${FRANK_BOARD}" FRANK_BOARD)
if(NOT FRANK_BOARD IN_LIST DUAL_BOARDS)
    message(FATAL_ERROR "frank-amiga dual: FRANK_BOARD must be one of ${DUAL_BOARDS}")
endif()
# The master's native USB is the keyboard/pad host (a hub); its console the UART.
if(FRANK_BOARD MATCHES "^(NA|NB)$" AND NOT DEFINED FRANK_CONSOLE)
    set(FRANK_CONSOLE uart CACHE STRING "Console: usb, uart or none")
endif()
if(NOT FRANK_SDK)
    set(FRANK_SDK ${CMAKE_CURRENT_LIST_DIR}/../frank-sdk)
endif()
include(${FRANK_SDK}/cmake/board.cmake)
include(${FRANK_SDK}/pico_sdk_import.cmake)
project(frank-amiga-dual C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()
add_subdirectory(${FRANK_SDK} frank-sdk)

file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/../version.txt _ver LIMIT_COUNT 1)   # "MAJOR MINOR"
string(REGEX MATCHALL "[0-9]+" _ver "${_ver}")
list(GET _ver 0 _maj)
list(GET _ver 1 _min)
if(_min LESS 10)
    set(_min "0${_min}")
endif()
set(AMIGA_VERSION "${_maj}.${_min}")
set(OMEGA_DIR ${CMAKE_CURRENT_LIST_DIR}/omega)
set(COMMON_DIR ${CMAKE_CURRENT_LIST_DIR}/common)

# frank-sdk's linker script with this build's changes:
#   STACK_KB    the main stack (the emulator's cores run shallow); 0: 4 KB in SCRATCH_Y;
#   HOT_FILES   objects whose .text goes to SRAM (.data) instead of flash,
#               their seldom-run code (FRANK_COLD: .flashtext) staying behind;
#   EMU_FILES   objects whose .data / .bss form the ranges a savestate copies
#               (__emu_data_start__.., __emu_bss_start__..).
function(dual_linker_script target)
    cmake_parse_arguments(LS "" "STACK_KB" "HOT_FILES;EMU_FILES" ${ARGN})
    file(READ ${FRANK_SDK}/ld/memmap_frank.ld _ld)
    if(LS_STACK_KB EQUAL 0)
        # the main stack in SCRATCH_Y, as the SDK's default script has it: all
        # of main RAM for the emulator (nothing else may use SCRATCH_Y)
        string(REPLACE "LENGTH = 512k - 32k" "LENGTH = 512k" _ld "${_ld}")
        string(REPLACE "STACK_RAM(rwx) : ORIGIN = 0x20078000, LENGTH = 32k - 256" "STACK_RAM(rwx) : ORIGIN = 0x20081000, LENGTH = 4k" _ld "${_ld}")
        string(REPLACE "SCRATCH_Y(rwx) : ORIGIN = 0x20081000, LENGTH = 4k" "SCRATCH_Y(rwx) : ORIGIN = 0x20081000, LENGTH = 0" _ld "${_ld}")
    else()
        math(EXPR _origin "0x20080000 - ${LS_STACK_KB} * 1024" OUTPUT_FORMAT HEXADECIMAL)
        string(REPLACE "LENGTH = 512k - 32k" "LENGTH = 512k - ${LS_STACK_KB}k" _ld "${_ld}")
        string(REPLACE "ORIGIN = 0x20078000, LENGTH = 32k - 256" "ORIGIN = ${_origin}, LENGTH = ${LS_STACK_KB}k - 256" _ld "${_ld}")
    endif()
    if(LS_HOT_FILES)
        set(_ex "")
        foreach(_f ${LS_HOT_FILES})
            string(APPEND _ex " *${_f}.o *${_f}.obj")
        endforeach()
        set(_t "*libc.a:*lib_a-mem*.o *libc.a:*libc_a-mem*.o *libg.a:*libc_a-mem*.o *libm.a:) .text*)")
        string(FIND "${_ld}" "${_t}" _at)
        if(_at LESS 0)
            message(FATAL_ERROR "dual_linker_script: memmap_frank.ld's flash .text line changed")
        endif()
        string(REPLACE "${_t}" "*libc.a:*lib_a-mem*.o *libc.a:*libc_a-mem*.o *libg.a:*libc_a-mem*.o *libm.a:${_ex}) .text*)\n        *(.flashtext*) /* frank-amiga: the hot files' cold code */" _ld "${_ld}")
    endif()
    if(LS_EMU_FILES)
        set(_d "        . = ALIGN(4);\n        __emu_data_start__ = .;\n")
        set(_b "        __emu_bss_start__ = .;\n")
        foreach(_f ${LS_EMU_FILES})
            string(APPEND _d "        *${_f}.obj(.data .data.* .sdata .sdata.*) *${_f}.o(.data .data.* .sdata .sdata.*)\n")
            string(APPEND _b "        *${_f}.obj(.bss .bss.* .sbss .sbss.* COMMON) *${_f}.o(.bss .bss.* .sbss .sbss.* COMMON)\n")
        endforeach()
        string(APPEND _d "        . = ALIGN(4);\n        __emu_data_end__ = .;\n")
        string(APPEND _b "        . = ALIGN(4);\n        __emu_bss_end__ = .;\n")
        set(_dat "        *(.data*)\n")
        string(FIND "${_ld}" "${_dat}" _at)
        set(_bss "        __tbss_end = .;\n")
        string(FIND "${_ld}" "${_bss}" _at2)
        if(_at LESS 0 OR _at2 LESS 0)
            message(FATAL_ERROR "dual_linker_script: memmap_frank.ld's .data/.bss changed")
        endif()
        string(REPLACE "${_dat}" "${_d}${_dat}" _ld "${_ld}")
        string(REPLACE "${_bss}" "${_bss}${_b}" _ld "${_ld}")
    endif()
    set(_out ${CMAKE_CURRENT_BINARY_DIR}/${target}_memmap.ld)
    file(WRITE ${_out} "${_ld}")
    pico_set_linker_script(${target} ${_out})
endfunction()

if(FRANK_BOARD_ROLE STREQUAL "slave")
    include(slave/slave.cmake)
else()
    include(master/master.cmake)
endif()
