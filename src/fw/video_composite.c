// frank-amiga: composite PAL out of the display pins' DAC ladder (the M2's),
// frank-sdk's tv-software encoder (drivers/video/composite, frank-msx's from
// murmnes) in place of the HDMI back-end (-DAMIGA_COMPOSITE=ON).
//
// The encoder makes each line in a timer interrupt on the core that starts
// it (core 1, next to Denise) and takes its rows from a callback: 320 pixels
// of a 256-colour palette, 240 rows a field. The palette here is RGB 3-3-2
// and a row is the framebuffer's, its 0x0RGB colours through a table: the
// lowres pixel, a hires pair's average, an interlaced row's first line. The window is 240 of the Amiga's 256-line screen,
// following the picture (video_follow_picture: a full screen from its top).
//
// While a menu is open the encoder runs its 640x480 interlaced (the menus'
// rows, both lines); the Amiga's picture is 320 across, a hires pair
// averaged. PAL or NTSC (Display > TV system, from the next start); the
// emulation keeps its 50 Hz either way, paced by time.
//
// Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "video.h"

#include <string.h>
#include "pico/stdlib.h"
#include "graphics.h"

extern volatile uint32_t tv_fields;
extern volatile bool tv_hires_want;
void graphics_set_tv_pal(bool pal);
void graphics_set_row_callback(const uint8_t *(*fn)(uint32_t row));
void graphics_set_vsync_callback(void (*fn)(void));

#define TV_W 320
#define TV_H 240
#define FIELD_LINES 312                // 20 ms in 64 us lines
// Columns from the window's into the line (0: the standard screen's 320, all
// of them; the encoder's picture sits a few pixels right of centre, as a TV
// shows it)
#define SHIFT 0

static const amiga_row_t *fb;
static uint8_t rgb332[4096];          // 0x0RGB -> the palette's index
static uint8_t line[2 * TV_W];
static uint8_t squeezed[2 * TV_W];   // NTSC: the line in its middle 4/5
static bool ntsc;
static volatile bool menu_hi;         // asked: the menus' 640x480 (the encoder's interlaced hires)
static volatile bool hi_now;          // what the frame being sent is

// Two 0x0RGB colours' average (each channel's top three bits: no carry out)
static inline uint16_t avg12(uint16_t a, uint16_t b) { return (uint16_t)(((a & 0xEEE) + (b & 0xEEE)) >> 1); }

// 320 pixels: the lowres one, or a hires pair's average
static void __not_in_flash_func(row_lo)(const amiga_row_t *r, int c) {
    switch (r->mode) {
    case AMIGA_ROW_IDX8: {
        const uint8_t *ix = r->px.idx + 2 * c;
        for (int x = 0; x < TV_W; x++) line[x] = rgb332[avg12(r->pal[ix[2 * x] & 63], r->pal[ix[2 * x + 1] & 63])];
        break;
    }
    case AMIGA_ROW_LACE4: {   // the first field's line
        const uint8_t *n = r->px.nib[0] + c;
        for (int x = 0; x < TV_W; x++) line[x] = rgb332[avg12(r->pal[n[x] >> 4], r->pal[n[x] & 15])];
        break;
    }
    default: {
        const uint16_t *s = r->px.rgb + c;
        for (int x = 0; x < TV_W; x++) line[x] = rgb332[s[x] & 0xFFF];
        break;
    }
    }
}

// 640 pixels of output line `sub` of a row (the menus: interlaced rows)
static void __not_in_flash_func(row_hi)(const amiga_row_t *r, int c, int sub) {
    switch (r->mode) {
    case AMIGA_ROW_LACE4: {
        const uint8_t *n = r->px.nib[sub] + c;
        const uint16_t *pal = r->pal + 16 * sub;
        for (int x = 0; x < TV_W; x++) {
            line[2 * x] = rgb332[pal[n[x] >> 4]];
            line[2 * x + 1] = rgb332[pal[n[x] & 15]];
        }
        break;
    }
    case AMIGA_ROW_IDX8: {
        const uint8_t *ix = r->px.idx + 2 * c;
        for (int x = 0; x < 2 * TV_W; x++) line[x] = rgb332[r->pal[ix[x] & 63] & 0xFFF];
        break;
    }
    default: {
        const uint16_t *s = r->px.rgb + c;
        for (int x = 0; x < TV_W; x++) line[2 * x] = line[2 * x + 1] = rgb332[s[x] & 0xFFF];
        break;
    }
    }
}

// NTSC: the encoder's pixels are a quarter wider than PAL's (its samples at
// 4 x 3.58 MHz, a pixel the same number of them): 320 would run off a TV's
// sides. The line goes into its middle 256 (512), every fifth pixel left out.
static const uint8_t *__not_in_flash_func(squeeze)(int n) {
    const int m = n * 4 / 5, x0 = (n - m) / 2;
    memset(squeezed, 0, (size_t)x0);
    for (int x = 0; x < m; x++) squeezed[x0 + x] = line[x * 5 / 4];
    memset(squeezed + x0 + m, 0, (size_t)(n - x0 - m));
    return squeezed;
}

// The encoder's row: y of 240 a field, or (hires) 2y + the field of 480
static const uint8_t *__not_in_flash_func(tv_row)(uint32_t y) {
    const video_window_t *w = video_window();
    const int c = w->col + SHIFT;
    if (hi_now) {
        if (y >= 2u * (uint32_t)w->rows) return NULL;
        row_hi(&fb[w->row + (int)(y >> 1)], c, (int)(y & 1));
    } else {
        if (y >= (uint32_t)w->rows) return NULL;
        row_lo(&fb[w->row + (int)y], c);
    }
    return ntsc ? squeeze(hi_now ? 2 * TV_W : TV_W) : line;
}

// A field begins. A frame's first (tv_fields even, the encoder counts the
// second field first) is where the encoder takes up the mode asked for:
// the rows follow it from there.
static void __not_in_flash_func(tv_vsync)(void) {
    if (!(tv_fields & 1)) hi_now = tv_hires_want;
}

void video_composite_hires(bool on) { menu_hi = on; tv_hires_want = on; }

void hdmi_start(const amiga_row_t *framebuffer) {
    fb = framebuffer;
    for (int c = 0; c < 4096; c++)
        rgb332[c] = (uint8_t)((((c >> 9) & 7) << 5) | (((c >> 5) & 7) << 2) | ((c >> 2) & 3));
    graphics_set_row_callback(tv_row);
    graphics_set_vsync_callback(tv_vsync);
    tv_hires_want = menu_hi;
    hi_now = menu_hi;
    graphics_set_tv_pal(!ntsc);
    graphics_init();                     // the line timer: this core's (core 1)
    graphics_set_mode(GRAPHICSMODE_DEFAULT);
    for (int i = 0; i < 256; i++) {
        const uint32_t r = (uint32_t)((i >> 5) & 7) * 255 / 7, g = (uint32_t)((i >> 2) & 7) * 255 / 7,
                       b = (uint32_t)(i & 3) * 255 / 3;
        graphics_set_palette((uint8_t)i, r << 16 | g << 8 | b);
    }
}

void video_composite_ntsc(bool on) { ntsc = on; }

uint32_t hdmi_frames(void) { return tv_fields; }
// The emulation's pace: 50 frames a second whatever the TV system, as lines
// of 64 us (312.5 a PAL frame's 20 ms)
uint32_t hdmi_lines(void) { return (uint32_t)(time_us_64() / 64); }
uint32_t hdmi_frame_lines(void) { return FIELD_LINES; }
uint32_t hdmi_late_lines(void) { return 0; }
uint32_t hdmi_stalled_lines(void) { return 0; }
void hdmi_core1_cycles(uint32_t *irq, uint32_t *enc) { *irq = *enc = 0; }
void video_set_crt(int mode, int strength) { (void)mode, (void)strength; }

// The window: 320 lowres columns from 20 (the standard screen), 240 rows
// from 18: the standard 256-line screen less its last 16 lines (its top has
// the screen's title bar, menus and drag bar); 50 Hz
void video_composite_window(void) {
    video_cur_window.x = 0;
    video_cur_window.y = 0;
    video_cur_window.col = 20;
    video_cur_window.cols = TV_W;
    video_cur_window.row = 18;
    video_cur_window.rows = TV_H;
    video_cur_timing.hz = 50;
}
