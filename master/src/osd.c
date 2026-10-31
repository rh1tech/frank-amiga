/*
 * frank-amiga — master: the performance meter, and the way into the menus.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The menus themselves (F12 settings, F11 files) are frank-dino's UI,
 * ported in ui/: modal, full screen, the Amiga frozen meanwhile (ui/menu.c).
 * What stays here is the performance meter, drawn over the Amiga's picture
 * by the scanout row callback (osd_overlay_row(), from denise_row() on
 * core 1), and the entry points the keyboard and the console call.
 */
#include "osd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "ff.h"

#include "audio/audio.h"
#include "input.h"
#include "link_stream.h"
#include "media.h"
#include "stream.h"
#include "video/hstx_video.h"
#include "osd_font.h"
#include "usb_amiga.h"
#include "ui/menu.h"

/* ── Rendering (core 1, scanout interrupt) ─────────────────────────────── */
static uint32_t col_fg, col_bg, col_frame;

/* ── Performance meter ─────────────────────────────────────────────────
 * Two lines bottom right: "EMU 15.2ms 131%" is the slave's time per
 * emulated frame (core 0, pacing waits excluded; the share of the frame
 * period it needs, inverted: above 100 % there is headroom), "FPS 49.9
 * 504MHz" the emulated frames per second. */
#define METER_COLS 16
#define METER_ROWS 2
static char meter_text[METER_ROWS][METER_COLS];
static volatile bool meter_on;
static uint32_t meter_x0, meter_row0;      /* box corner (output px, source rows) */

void osd_meter_set(bool on) {
    meter_x0 = video_width() - (METER_COLS * 16u + 8u) - 8u;
    meter_row0 = video_rows() - (METER_ROWS * 8u + 4u) - 4u;
    meter_on = on;
}

bool osd_meter_on(void) { return meter_on; }

void osd_meter_frame(uint32_t emu_tenths) {
    static uint64_t t0;
    static uint32_t frames;
    const uint64_t now = time_us_64();
    frames++;
    if (!t0) { t0 = now; frames = 0; return; }
    const uint64_t dt = now - t0;
    if (dt < 1000000u) return;
    /* The frame period the emulator is paced to: the display's refresh. */
    const uint32_t period = strstr(video_mode_name(), "p60") ? 16667u : 20000u;
    const uint32_t fps10 = (uint32_t)(((uint64_t)frames * 10000000u + dt / 2u) / dt);
    char l[2][32];
    snprintf(l[0], sizeof l[0], "EMU%3lu.%lums%4lu%%", (unsigned long)(emu_tenths / 10u),
             (unsigned long)(emu_tenths % 10u), (unsigned long)(emu_tenths ? period / emu_tenths : 0u));
    snprintf(l[1], sizeof l[1], "FPS%3lu.%lu%5luMHz", (unsigned long)(fps10 / 10u),
             (unsigned long)(fps10 % 10u), (unsigned long)(clock_get_hz(clk_sys) / 1000000u));
    for (int r = 0; r < METER_ROWS; r++) {
        memset(meter_text[r], ' ', METER_COLS);
        const size_t n = strlen(l[r]);
        memcpy(meter_text[r], l[r], n < METER_COLS ? n : METER_COLS);
    }
    t0 = now;
    frames = 0;
}

static void __not_in_flash_func(meter_row)(uint32_t row, uint32_t *out) {
    const uint32_t box_rows = METER_ROWS * 8u + 4u, box_w = METER_COLS * 16u + 8u;
    if (row < meter_row0 || row >= meter_row0 + box_rows) return;
    const uint32_t y = row - meter_row0;
    uint32_t *o = out + meter_x0;
    if (y < 2u || y >= box_rows - 2u) {
        for (uint32_t x = 0; x < box_w; x++) o[x] = col_frame;
        return;
    }
    o[0] = o[1] = o[2] = o[3] = col_frame;
    o[box_w - 1] = o[box_w - 2] = o[box_w - 3] = o[box_w - 4] = col_frame;
    const uint32_t ty = y - 2u, r = ty >> 3, gy = ty & 7u;
    uint32_t *p = o + 4;
    for (uint32_t c = 0; c < METER_COLS; c++) {
        const uint8_t bits = osd_font[(uint8_t)meter_text[r][c] * 8u + gy];
        for (uint32_t b = 0; b < 8; b++) {
            const uint32_t v = (bits >> b) & 1u ? col_fg : col_bg;
            p[0] = p[1] = v;
            p += 2;
        }
    }
}

void __not_in_flash_func(osd_overlay_row)(uint32_t row, uint32_t *out, uint32_t width) {
    (void)width;
    if (meter_on) meter_row(row, out);
}

/* ── the menus (ui/) ────────────────────────────────────────────────── */

void osd_toggle(void) { menu_request(MENU_SETTINGS); }
void osd_fm_toggle(void) { menu_request(MENU_FILES); }
bool osd_active(void) { return menu_is_open(); }
void osd_key(uint8_t hid, bool down) {
    if (down) menu_hid_key(hid, false);
}

void osd_init(void) {
    col_fg = video_rgb12_to_888(0xEEE);
    col_bg = video_rgb12_to_888(0x125);
    col_frame = video_rgb12_to_888(0x8AF);
}
