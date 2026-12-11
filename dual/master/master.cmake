# frank-amiga, two chips — the master (NA: FRANK Next rev A, NB: rev B):
# Denise (the slave's stream into pixels) on its own HSTX scan-out, the sound,
# the card, the USB input, the menus, the console. Included by ../CMakeLists.txt.
set(M ${CMAKE_CURRENT_LIST_DIR})
set(UI ${CMAKE_CURRENT_LIST_DIR}/../../src/ui)
set(FLUX ${CMAKE_CURRENT_LIST_DIR}/../../src/flux)   # IPF / SCP images, shared with the one-chip build
add_executable(frank-amiga-master
    ${M}/src/main.c
    ${M}/src/console.c
    ${M}/src/bringup.c
    ${M}/src/video/hstx_video.c
    ${M}/src/video/hdmi_island.c
    ${M}/src/audio/audio_frank.c
    ${M}/src/usb/ahid.c
    ${M}/src/stream.c
    ${M}/src/input.c
    ${M}/src/media.c
    ${FLUX}/scp.c
    ${FLUX}/ipf.c
    ${M}/src/osd.c
    ${M}/src/usb_amiga.c
    ${M}/src/denise/denise_c1.c
    ${M}/src/denise/denise_frames.c
    ${M}/src/denise/denise_audio.c
    # the menus: the Workbench-style UI shared with the one-chip build (src/ui),
    # this build's session, surface, settings tree and file actions (src/ui here)
    ${UI}/ui_browser.c ${UI}/ui_dialog.c ${UI}/ui_font.c ${UI}/ui_gfx.c ${UI}/ui_nav.c ${UI}/ui_render.c
    ${M}/src/ui/menu.c ${M}/src/ui/vga.c ${M}/src/ui/ui_tree.c ${M}/src/ui/host.c
    ${COMMON_DIR}/amiga_link.c
    ${OMEGA_DIR}/AudioMix.c
)
target_include_directories(frank-amiga-master PRIVATE ${M}/src ${M}/src/usb ${M}/src/ui ${UI} ${FLUX}
    ${COMMON_DIR} ${COMMON_DIR}/amiga ${COMMON_DIR}/link ${OMEGA_DIR})
target_compile_definitions(frank-amiga-master PRIVATE
    FW_VERSION="${AMIGA_VERSION}"
    LINK_MAGIC=0x41474D41u       # "AMGA": frank-sdk's link frames with our magic (amiga_link.h)
    PICO_BUILD=1 OMEGA_VIDEO_STANDARD=1 OMEGA_VIDEO_RUNTIME=1 OMEGA_ENABLE_HDMI=1 OMEGA_RTG=0
    RING_WORDS=12288u            # 48 KB render ring (master SRAM is tight)
    FRANK_AUDIO_RING=8192        # 170 ms at 48 kHz, as the I2S ring was (32 KB)
    FRANK_CORE1_STACK=256)       # frank_launch_core1()'s, unused: core 1 runs on SCRATCH_X (multicore_launch_core1)
target_compile_options(frank-amiga-master PRIVATE -O2 -Wall -Wno-unused-parameter -Wno-unused-function)
target_link_libraries(frank-amiga-master
    frank_link frank_storage frank_input frank_audio
    pico_stdlib pico_multicore hardware_clocks hardware_dma hardware_pio
    hardware_pll hardware_vreg hardware_watchdog)
frank_firmware(frank-amiga-master NAME frank-amiga-master)
frank_console_wrap_getchar(frank-amiga-master)
dual_linker_script(frank-amiga-master STACK_KB 0)   # the main stack in SCRATCH_Y, core 1's in SCRATCH_X, as before
