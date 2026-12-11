/*
 * frank-amiga (one chip) — the menus' drawing surface on the Amiga's
 * framebuffer.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The menus draw a 640x256 Workbench hires screen of 16 pens (vga.h) into
 * a buffer in PSRAM; vga_ui_present() puts it on the framebuffer the
 * scan-out shows (main.c's fb), as AMIGA_ROW_IDX8 rows: 720 hires pixels a
 * row, each row two output lines - a PAL hires screen as the Amiga shows
 * one. The surface sits in the middle of the part of the framebuffer the
 * video mode shows (video_window()); a 480-line mode shows 240 of its rows.
 *
 * The Amiga is stopped while a menu is open and its renderer idle, so the
 * framebuffer is the menu's; when the menu closes the Amiga's next frame
 * paints every row again.
 */
#include "vga.h"

#include <string.h>

#include "pico/stdlib.h"

#include "frank/psram.h"
#include "amiga.h"
#include "video.h"
#include "fw_main.h"

#define UI_BYTES (VGA_UI_W * VGA_UI_H)

static uint8_t surface[UI_BYTES] FRANK_PSRAM_BSS __attribute__((aligned(4)));
uint8_t *vga_ui_fb = surface;

/* Workbench 2/3's pens (grey, black, white, blue) and the shades ui_gfx.h
 * adds, as the framebuffer's 0x0RGB. */
static const uint16_t palette[16] = {
    0x0AAA,   /* C_BG        WB grey (pen 0) */
    0x0AAA,   /* C_PANEL     grey */
    0x0999,   /* C_PANEL_ALT a shade darker */
    0x0000,   /* C_SEP       black (pen 1) */
    0x0000,   /* C_TEXT      black */
    0x0555,   /* C_TEXT_DIM  dark grey */
    0x0FFF,   /* C_WHITE     white (pen 2) */
    0x068B,   /* C_SEL_BG    WB blue (pen 3) */
    0x09AC,   /* C_SEL_BAND  pale blue */
    0x0E92,   /* C_ACCENT    orange */
    0x0AAA,   /* C_FOOT_BG   grey */
    0x0000,   /* C_SHADOW    black */
    0x0E44,   /* C_ICON_R */
    0x0FD5,   /* C_ICON_Y */
    0x05A5,   /* C_ICON_C    (green) */
    0x0777,   /* C_DISABLED  ghosted text */
};

static vga_mode_t mode;
static uint16_t pal_override[16];
static bool have_override;

vga_mode_t vga_get_mode(void) { return mode; }

void vga_set_mode(vga_mode_t m) {
    if (m == mode) return;
    mode = m;
    if (m == VGA_MODE_UI) {
        /* the Amiga's renderer (core 1) finishes what it had queued */
        sleep_ms(40);
    }
}

void vga_set_palette(const uint16_t *pal16) {
    if (pal16) memcpy(pal_override, pal16, sizeof pal_override);
    have_override = pal16 != NULL;
}

static void row_fill(amiga_row_t *r, const uint16_t *pal) {
    r->mode = AMIGA_ROW_IDX8;
    r->ncol[0] = r->ncol[1] = 16;
    r->pad = 0;
    memcpy(r->pal, pal, 16 * sizeof(uint16_t));
}

void vga_ui_present(void) {
    if (mode != VGA_MODE_UI) return;
    amiga_row_t *fb = fw_framebuffer();
    const video_window_t *w = video_window();
    const uint16_t *pal = have_override ? pal_override : palette;
    /* the surface's rows in the window's middle, cropped to it */
    int skip = 0, r0 = w->row;
    if (w->rows >= VGA_UI_H) r0 = w->row + (w->rows - VGA_UI_H) / 2;
    else skip = (VGA_UI_H - w->rows) / 2;
    /* its columns likewise (hires pixels: two a lowres column) */
    int x0 = w->col * 2, cut = 0;
    if (w->cols * 2 >= VGA_UI_W) x0 += (w->cols * 2 - VGA_UI_W) / 2;
    else cut = (VGA_UI_W - w->cols * 2) / 2;
    const int n = VGA_UI_W - 2 * cut;
    for (int r = 0; r < AMIGA_FB_H; r++) {
        amiga_row_t *row = &fb[r];
        const int y = r - r0 + skip;
        row_fill(row, pal);
        if (y < 0 || y >= VGA_UI_H) {
            memset(row->px.idx, 0, AMIGA_OUT_W);
            continue;
        }
        if (x0 > 0) memset(row->px.idx, 0, (size_t)x0);
        memcpy(row->px.idx + x0, surface + y * VGA_UI_W + cut, (size_t)n);
        if (x0 + n < AMIGA_OUT_W) memset(row->px.idx + x0 + n, 0, (size_t)(AMIGA_OUT_W - x0 - n));
    }
}

bool vga_ui_row(uint32_t row, uint32_t *out, uint32_t width) {
    (void)row; (void)out; (void)width;
    return false;
}
