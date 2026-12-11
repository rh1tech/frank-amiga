/*
 * frank-amiga — master: the menu's drawing surface on the HDMI output.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The palette is Workbench 2/3's: grey, black, white and blue (pens 0-3),
 * plus a few shades for what four pens cannot say (ui_gfx.h).
 */
#include "vga.h"

#include <string.h>

#include "pico/stdlib.h"

#include "denise/denise_frames.h"
#include "video/hstx_video.h"

uint8_t *vga_ui_fb;          /* the one drawn into: not on screen */
static uint8_t *ui_front;    /* the one on screen */
static uint8_t *volatile ui_next;   /* to show from the next frame's top */

#define UI_BYTES (VGA_UI_W * VGA_UI_H)

static uint32_t palette[16] = {   /* RAM: read in the scanout interrupt */
    0xAAAAAA,   /* C_BG        WB grey (pen 0) */
    0xAAAAAA,   /* C_PANEL     grey */
    0x999999,   /* C_PANEL_ALT a shade darker (unfocused selection, tracks) */
    0x000000,   /* C_SEP       black (pen 1): shadows, rules */
    0x000000,   /* C_TEXT      black */
    0x555555,   /* C_TEXT_DIM  dark grey */
    0xFFFFFF,   /* C_WHITE     white (pen 2): shine, highlight text */
    0x6688BB,   /* C_SEL_BG    WB blue (pen 3): fill, active title */
    0x8FA3C4,   /* C_SEL_BAND  pale blue: selection of the pane without focus */
    0xEE9922,   /* C_ACCENT    orange: status messages */
    0xAAAAAA,   /* C_FOOT_BG   grey */
    0x000000,   /* C_SHADOW    black */
    0xEE4444,   /* C_ICON_R */
    0xFFDD55,   /* C_ICON_Y */
    0x55AA55,   /* C_ICON_C    (green) */
    0x7A7A7A,   /* C_DISABLED  ghosted text */
};

static volatile vga_mode_t mode;
static uint32_t surf_skip;          /* surface rows above the display (480-line modes) */
/* After the menu: blank until the Amiga shows a frame drawn since (the one
 * on screen held the menu). */
static volatile bool blank;
static volatile uint32_t blank_frames;

vga_mode_t vga_get_mode(void) { return mode; }

void vga_set_mode(vga_mode_t m) {
    if (m == mode) return;
    if (m == VGA_MODE_UI) {
        /* Both Amiga frames are the menu's while it is open: it draws
         * into the one hidden and shows it whole (vga_ui_present()), so
         * no half-drawn picture is ever on screen. The Amiga's picture
         * stays up until the menu's first is ready. */
        ui_front = denise_frames_front();
        vga_ui_fb = denise_frames_back();
        ui_next = NULL;
        surf_skip = video_rows() < VGA_UI_H ? (VGA_UI_H - video_rows()) / 2u : 0u;
        blank = false;
    } else {
        blank_frames = dvi_frames_shown;
        blank = true;
    }
    mode = m;
}

void vga_ui_present(void) {
    if (mode != VGA_MODE_UI || memcmp(vga_ui_fb, ui_front, UI_BYTES) == 0) return;
    ui_next = vga_ui_fb;
    for (int t = 0; ui_next && t < 100; t++) sleep_ms(1);   /* a frame at most */
    if (ui_next) { ui_front = ui_next; ui_next = NULL; }    /* no scanout? */
    vga_ui_fb = denise_frames_other(ui_front);
    memcpy(vga_ui_fb, ui_front, UI_BYTES);   /* go on drawing over the same */
}

bool __not_in_flash_func(vga_ui_row)(uint32_t row, uint32_t *out, uint32_t width) {
    if (mode != VGA_MODE_UI) {
        if (!blank) return false;
        if (dvi_frames_shown != blank_frames) { blank = false; return false; }
        for (uint32_t x = 0; x < width; x++) out[x] = 0;
        return true;
    }
    if (row == 0 && ui_next) { ui_front = ui_next; ui_next = NULL; }
    const uint32_t y = row + surf_skip;
    if (y >= VGA_UI_H) {
        for (uint32_t x = 0; x < width; x++) out[x] = palette[0];
        return true;
    }
    const uint8_t *src = ui_front + y * VGA_UI_W;
    const uint32_t n = width < VGA_UI_W ? width : VGA_UI_W;
    for (uint32_t x = 0; x < n; x++) out[x] = palette[src[x] & 15u];
    for (uint32_t x = n; x < width; x++) out[x] = palette[0];
    return true;
}
