// frank-amiga (one chip): an Amiga 500 / 500+ / 600 / 1200 / CD32 on one RP2350
// with 8 MB of QSPI PSRAM, on frank-sdk.
//
// The emulation is pico-amiga's (drewpo28/pico-amiga, GPL-3.0: src/amiga and
// Musashi), and so is this loop's pacing; the board is frank-sdk's.
//
//   core 0: the emulator, the card, the input, the sound tick, the menus
//   core 1: the scan-out (video_hstx.c / video_pio.c, or video_vga.c) and
//           Denise's rendering (amiga_render_pump)
//
// The PSRAM block the Amiga takes (FRANK_PSRAM_BSS, `amiga_mem`):
//   +0       chip RAM, 2 MB (the A500's slow RAM is its second 512 KB)
//   +2 MB    Kickstart ROM buffer (512 KB), extended ROM buffer (512 KB)
//   +3 MB    16 KB the meter's spare, the floppy's MFM track (16 KB), the
//            audio ring (16 KB), 12 KB spare
//   +3 MB + 60 KB   the DMS area and the fast RAM board (machine.cpp)
// ROMs: the built-in ones (roms.cmake, ROMS_DIR at build time) or the card's.
// Settings: /amiga/frank-amiga.ini (config.cpp).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "frank/platform.h"
#include "frank/storage.h"
#include "ff.h"
#include "amiga.h"
#include "audio_out.h"
#include "board.h"
#include "console_cmds.h"
#include "fw_main.h"
#include "input.h"
#include "machine.h"
#include "menu.h"
#include "perf_log.h"
#include "settings.h"
#include "stats.h"
#include "video.h"
#include "welcome.h"

#define KB (1024u)
#define MB (1024u * 1024u)

#define AMIGA_MEM   (7u * MB)         // the Amiga's share of the 8 MB PSRAM
#define CHIP_AREA   (2u * MB)
#define MISC        (60u * KB)
#define AUDIO_FRAMES 4096             // the ring: 16 KB in PSRAM

static amiga_row_t fb[AMIGA_FB_H];
static uint8_t amiga_mem[AMIGA_MEM] FRANK_PSRAM_BSS __attribute__((aligned(65536)));

static bool card;
static uint32_t fps10, emu_last_us;

amiga_row_t *fw_framebuffer(void) { return fb; }
uint8_t *fw_chip_ram(void) { return amiga_mem; }
bool fw_card(void) { return card; }
bool fw_card_remount(void) { card = frank_sd_mount() == FR_OK; return card; }
uint32_t fw_fps10(void) { return fps10; }
uint32_t fw_emu_us(void) { return emu_last_us; }

// Crumbs (frank_crumb): where the main loop is, for safe mode after a hang.
enum { CR_BOOT = 1, CR_FRAME, CR_MENU, CR_WAIT };

// Core 1: the scan-out, and Denise's rendering (amiga_render_async). The PIO
// HDMI back-end never returns from video_start(): its encode loop pumps the
// renderer between lines itself.
static void core1_main(void) {
    frank_prof_core1_init();         // ~C prof1~: this core's PC samples
    video_start(fb);
    for (;;) amiga_render_pump();
}

void fw_service(void) {
    input_poll();
    settings_dvi_check();            // DEL held at power-on (frank_input)
    frank_console_poll(NULL, console_cmd);
    console_cmds_tick();
    frank_prof_dump_if_done();       // ~C prof~: the samples, once taken
    frank_watchdog_feed();
    frank_crumb_tick();
}

int main(void) {
    frank_init(FW_NAME, FW_VERSION);
    console_cmds_init();
    // The scan-out's ping-pong DMA: claimed before anything else takes them.
    dma_channel_claim(0);
    dma_channel_claim(1);
    frank_crumb(CR_BOOT, 1);
    card = frank_sd_mount() == FR_OK;
    if (card) settings_load();
    const int mhz = (int)(clock_get_hz(clk_sys) / 1000000u);
    frank_crumb(CR_BOOT, 2);
    video_select();                  // VGA or HDMI on the display pins
    video_set_mode(settings_video_mode(), mhz);
    printf("frank-amiga %s: %d MHz, card %s, video %s mode %d\n", FW_VERSION, mhz,
           card ? "ok" : "none", video_out_name(), video_mode());
#if AMIGA_COMPOSITE
    video_composite_ntsc(settings_tv_ntsc());
#endif
    // core 1 on SCRATCH_X (4 KB, pico-amiga's): main RAM is the framebuffer's
    multicore_launch_core1(core1_main);
    input_init();
    frank_crumb(CR_BOOT, 3);

    uint8_t *const ps = amiga_mem;
    amiga_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.chip_ram = ps;              // sizes and chipset: machine_select_rom (Config::machine)
    cfg.slow_ram = ps + 512 * KB;
    uint8_t *const hi = ps + CHIP_AREA + 1 * MB;
    stats_buffer(hi);                // 16 KB
    cfg.track = (uint16_t *)(hi + 16 * KB);
    int16_t *audio_ring = (int16_t *)(hi + 32 * KB);
    machine_init(ps + CHIP_AREA, ps + CHIP_AREA + 512 * KB, hi + MISC,
                 AMIGA_MEM - (CHIP_AREA + 1 * MB) - MISC, CHIP_AREA);

    // No Kickstart: the error screen, and the card looked at again every second
    // (put in, swapped, or a ROM uploaded to it); the Amiga starts once there is
    // one, or with AROS (built in) when the user says so. That choice is saved
    // when there is a card, as F12 Machine saves one.
    while (!machine_select_rom(&cfg)) {
        if (welcome_error(card, machine_aros_built_in()) == WELCOME_START_AROS) {
            settings_use_aros(card);
            continue;
        }
        if (fw_card_remount()) settings_load();
    }
    welcome_error_done();
    cfg.framebuffer = fb;
    cfg.audio_ring = audio_ring;
    cfg.audio_frames = AUDIO_FRAMES;
    cfg.row_done = stats_row;        // the meter and the drive icon, drawn on their rows
    cfg.prof_clock = board_cycles;   // where the frame time goes (the meter, `perf`)
    amiga_init(&cfg);
    if (card) machine_restore_disks();

#if AMIGA_DVI
    audio_out_start(audio_ring, AUDIO_FRAMES, AUDIO_OUT_AUTO);   // no HDMI sound: the analog output
#else
    audio_out_start(audio_ring, AUDIO_FRAMES, settings_audio_out() == 1 ? AUDIO_OUT_HDMI : AUDIO_OUT_AUTO);
#endif
    settings_apply_sound();
    settings_apply_video();
    printf("%s (%u KB chip, %u KB fast), %s, audio %s\n", machine_name(), (unsigned)(machine_chip_size() / KB),
           (unsigned)(machine_fast_size() / KB), machine_rom_name(), audio_out_name());

    frank_watchdog_start(8000);   // long card jobs feed it (snapshot.cpp)
    frank_boot_ok();
    welcome_show(card);              // the power-on screen; any key cuts it short

    // A frame starts when the scan-out is 70% into its picture (pico-amiga).
    // There is one framebuffer: Denise (core 1) paints row r while the
    // scan-out reads it, and starting at the frame's top, a frame that takes
    // about as long as the scan-out crossed the beam halfway down. From 70% on,
    // each row is painted after the scan-out has shown it and before it shows
    // it again: one frame of latency, never a cut.
    const uint32_t total = video_frame_lines();
    uint32_t next = video_lines();
    next += total * 7 / 10 + total - next % total;
    uint32_t fps_frames = 0, fps_t0 = time_us_32();
    for (uint32_t frame = 0;; frame++) {
        frank_crumb(CR_WAIT, frame);
        // Warp (Win+F2, or Drives > Warp while loading with a disk loading;
        // pico-amiga's): no wait for the grid, the sound silent (the ring fills
        // faster than it plays), a picture drawn only when the scan-out has
        // begun a new one. Back from it, the grid starts over where a frame would.
        static bool warping;
        static uint32_t warp_vf;
        const bool warp = settings_warp();
        if (warp != warping) {
            warping = warp;
            amiga_set_audio_mute(warp);
            if (!warp) {
                next = video_lines();
                next += total * 7 / 10 + total - next % total;
            }
        }
        if (!warp)
            while ((int32_t)(video_lines() - next) < 0) fw_service();
        fw_service();
        // A slow frame simply runs late (the next starts at once, back on the
        // grid); more than a frame late, the grid moves on.
        const uint32_t late = warp ? 0 : video_lines() - next;
        if (!warp) next += total + late / total * total;
        // The menus: the Amiga stands still while one is open.
        const int m = input_menu_request();
        if (m) menu_request(m == INPUT_MENU_SETTINGS ? MENU_SETTINGS : MENU_FILES);
        if (menu_requested()) {
            frank_crumb(CR_MENU, 0);
            menu_poll();
            next = video_lines();
            next += total * 7 / 10 + total - next % total;
            continue;
        }
        frank_crumb(CR_FRAME, frame);
        input_frame();
        if (input_reset_requested()) amiga_reset(false);
        amiga_set_profiling(perf_log_on || stats_active());
        // Frame skipping (pico-amiga): a frame that starts over a quarter of a
        // frame (frank-amiga; was a millisecond) behind its grid is emulated
        // but not drawn, until the emulation is back on the grid; after
        // SKIP_MAX in a row one is drawn whatever the delay. A game whose frames
        // average under 20 ms with a few over (Castlevania AGA: 18.7) catches
        // up by itself: the millisecond dropped 6 frames a second there.
        enum { SKIP_MAX = 4 };
        static uint8_t skipped;
        bool skip = settings_frame_skip() && late > total / 4 && skipped < SKIP_MAX;
        // Interlace that does not fit: one field drawn, on both fields' lines,
        // 25 pictures a second; back to both once 50 drawn frames in a row took
        // under 18 ms.
        static bool one_field;
        static uint8_t fits;
        const int lace = amiga_lace_field();
        if (lace < 0) one_field = false;
        else {
            if (skip && !one_field) { one_field = true; fits = 0; }
            if (one_field && lace == 1) skip = true;
        }
        if (warp) {
            skip = video_frames() == warp_vf;
            if (!skip) warp_vf = video_frames();
        }
        amiga_set_render_skip(skip);
        skipped = skip ? skipped + 1 : 0;
        // Code in fast RAM slows down when the emulation itself runs late
        // (pico-amiga's throttle; a fast RAM board only).
        enum { THR_MAX = 48 };
        static uint8_t thr, thr_calm;
        static uint32_t emu_last;
        static bool skip_last;
        if (machine_fast_size()) {
            const bool over = settings_frame_skip() ? skip_last && emu_last > 15000 : emu_last > 19000;
            if (over) { thr = thr + 2 > THR_MAX ? THR_MAX : thr + 2; thr_calm = 0; }
            else if (thr && emu_last < 13000 && ++thr_calm >= 4) { thr--; thr_calm = 0; }
        } else thr = 0;
        amiga_set_fast_throttle(thr);
        perf_log_throttle(thr);
        const uint32_t t_emu = time_us_32();
        amiga_run_frame();
        const uint32_t emu_us = time_us_32() - t_emu;
        emu_last = emu_last_us = emu_us;
        skip_last = skip;
        if (one_field && !skip) {
            if (emu_us >= 18000) fits = 0;
            else if (++fits >= 50) one_field = false;
        }
        video_follow_picture();
        stats_frame(emu_us, skip);
        machine_frame();
        perf_log_frame(emu_us, skip);
        fps_frames++;
        const uint32_t now = time_us_32();
        if (now - fps_t0 >= 1000000u) {
            fps10 = (uint32_t)((uint64_t)fps_frames * 10000000u / (now - fps_t0));
            fps_frames = 0;
            fps_t0 = now;
        }
    }
}
