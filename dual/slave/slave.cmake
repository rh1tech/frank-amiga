# frank-amiga, two chips — the slave (SL: FRANK Next rev A, SB: rev B):
# the 68000 / 68EC020 on core 1, Agnus / CIA / Paula timing on core 0.
# Included by ../CMakeLists.txt.
set(S ${CMAKE_CURRENT_LIST_DIR})
add_executable(frank-amiga-slave
    ${S}/src/main.c
    ${S}/src/host_link.c
    ${S}/src/link_pump.c
    ${S}/src/upload.c
    ${S}/src/hdf.c
    ${S}/src/savestate.c
    ${S}/src/cpu/m68k_loop.S
    ${S}/src/cpu/m68k_asm.c
    ${COMMON_DIR}/amiga/Collision.c
    ${COMMON_DIR}/amiga_link.c
    ${S}/src/platform/Memory.c
    ${S}/src/platform/MemoryBoot.c
    ${S}/src/platform/Planar.c
    ${OMEGA_DIR}/Audio.c ${OMEGA_DIR}/Blitter.c ${OMEGA_DIR}/Chipset.c ${OMEGA_DIR}/CIA.c
    ${OMEGA_DIR}/CPU.c ${OMEGA_DIR}/debug.c ${OMEGA_DIR}/DMA.c ${OMEGA_DIR}/Floppy.c
    ${OMEGA_DIR}/Expansion.c ${OMEGA_DIR}/Gayle.c ${OMEGA_DIR}/KickSmash.c
    ${OMEGA_DIR}/m68kcpu.c ${OMEGA_DIR}/m68kdasm.c ${OMEGA_DIR}/m68kopac.c
    ${OMEGA_DIR}/m68kopdm.c ${OMEGA_DIR}/m68kopnz.c ${OMEGA_DIR}/m68kops.c
)
# Platform headers (Memory.h, Host.h, board_config.h) must shadow anything
# of the same name; omega's own "../omega/X.h" includes resolve through OMEGA_DIR.
target_include_directories(frank-amiga-slave PRIVATE
    ${S}/src ${S}/src/platform ${COMMON_DIR} ${COMMON_DIR}/amiga ${COMMON_DIR}/link ${OMEGA_DIR})
target_compile_definitions(frank-amiga-slave PRIVATE
    FW_VERSION="${AMIGA_VERSION}"
    LINK_MAGIC=0x41474D41u       # "AMGA": frank-sdk's link frames with our magic (amiga_link.h)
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
    RING_WORDS=6600u             # ~26 KB: core 1 fills it itself (host_link.c); 7000 before frank-sdk
    PICO_CORE1_STACK_SIZE=0x1000 # core 1: all of SCRATCH_X (multicore_launch_core1)
    FRANK_CORE1_STACK=256        # frank_launch_core1()'s, never used here
)
target_compile_options(frank-amiga-slave PRIVATE
    -O3 -Wall -Wno-unused-function -Wno-unused-variable
    -Wno-implicit-fallthrough -Wno-unused-parameter)
target_link_libraries(frank-amiga-slave
    frank_link pico_stdlib pico_multicore hardware_clocks hardware_dma hardware_pio
    hardware_pll hardware_vreg hardware_watchdog)
frank_firmware(frank-amiga-slave NAME frank-amiga-slave)
# Hot code in SRAM, cold Musashi handlers in flash, which leaves SRAM for chip
# RAM banks (MemoryBoot.c); the emulated machine's variables as one range for
# savestate.c. The main stack in SCRATCH_Y, core 1's in SCRATCH_X, as before.
dual_linker_script(frank-amiga-slave STACK_KB 0
    HOT_FILES DMA.c Collision.c CIA.c Blitter.c Floppy.c Audio.c Chipset.c m68kcpu.c Memory.c
              host_link.c link_pump.c link_bus.c link_session.c
    EMU_FILES Audio.c Blitter.c Chipset.c CIA.c CPU.c DMA.c Expansion.c Floppy.c Gayle.c
              KickSmash.c m68kcpu.c debug.c Collision.c Memory.c MemoryBoot.c)
