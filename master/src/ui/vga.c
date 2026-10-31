/*
 * frank-amiga — master: the menu's drawing surface on the HDMI output.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The palette is frank-dino's "Slate" theme (pico-speccy's kUiPalette):
 * this output is RGB888, so its colours need none of the dithering the
 * 6-bit VGA there does.
 */
#include "vga.h"

#include "pico/stdlib.h"

#include "denise/denise_frames.h"
#include "video/hstx_video.h"

uint8_t *vga_ui_fb;

static uint32_t palette[16] = {   /* RAM: read in the scanout interrupt */
    0x101116,   /* C_BG */
    0x1C232F,   /* C_PANEL */
    0x262D3A,   /* C_PANEL_ALT */
    0x343A4B,   /* C_SEP */
    0xE8EDEF,   /* C_TEXT */
    0x8B95A7,   /* C_TEXT_DIM */
    0xFFFFFF,   /* C_WHITE */
    0x3A6DF6,   /* C_SEL_BG */
    0x2A3445,   /* C_SEL_BAND */
    0x4ADD84,   /* C_ACCENT */
    0x16212A,   /* C_FOOT_BG */
    0x081013,   /* C_SHADOW */
    0xE23A3A,   /* C_ICON_R */
    0xEFC43A,   /* C_ICON_Y */
    0x3AC7E2,   /* C_ICON_C */
    0x5A6477,   /* C_DISABLED */
};

static volatile vga_mode_t mode;
static uint32_t surf_y0;            /* first output row of the surface */
/* After the menu: blank until the Amiga shows a frame drawn since (the one
 * on screen held the menu). */
static volatile bool blank;
static volatile uint32_t blank_frames;

vga_mode_t vga_get_mode(void) { return mode; }

void vga_set_mode(vga_mode_t m) {
    if (m == mode) return;
    if (m == VGA_MODE_UI) {
        vga_ui_fb = denise_frames_front();
        surf_y0 = (video_rows() - VGA_UI_H) / 2u;
        blank = false;
    } else {
        blank_frames = dvi_frames_shown;
        blank = true;
    }
    mode = m;
}

bool __not_in_flash_func(vga_ui_row)(uint32_t row, uint32_t *out, uint32_t width) {
    if (mode != VGA_MODE_UI) {
        if (!blank) return false;
        if (dvi_frames_shown != blank_frames) { blank = false; return false; }
        for (uint32_t x = 0; x < width; x++) out[x] = 0;
        return true;
    }
    const uint32_t y0 = surf_y0;
    if (row < y0 || row >= y0 + VGA_UI_H || width < 2u * VGA_UI_W) {
        for (uint32_t x = 0; x < width; x++) out[x] = palette[0];
        return true;
    }
    const uint8_t *src = vga_ui_fb + (row - y0) * VGA_UI_W;
    const uint32_t x0 = (width - 2u * VGA_UI_W) / 2u;
    for (uint32_t x = 0; x < x0; x++) out[x] = palette[0];
    uint32_t *o = out + x0;
    for (uint32_t x = 0; x < VGA_UI_W; x++) {
        const uint32_t v = palette[src[x] & 15u];
        o[0] = v;
        o[1] = v;
        o += 2;
    }
    for (uint32_t x = x0 + 2u * VGA_UI_W; x < width; x++) out[x] = palette[0];
    return true;
}
