/*
 * frank-amiga — the menus' drawing surface (the ported frank-dino UI
 * draws into it, see ui_gfx.h); each build puts it on its own screen.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * frank-dino's vga.h names, so its UI files come across: a 640x256
 * surface of 16 colours, a PAL Workbench hires screen (each pixel one
 * HDMI pixel wide and two lines tall, as a hires non-interlaced Amiga
 * screen shows). There is no memory to
 * spare for it: the menu is modal (the Amiga is frozen while it is open),
 * so it borrows the Amiga frame on screen (denise_frames.c), which the
 * Amiga redraws in full when it resumes.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VGA_UI_W 640
#define VGA_UI_H 256

typedef enum { VGA_MODE_AMIGA = 0, VGA_MODE_UI } vga_mode_t;

/* The surface: one byte (a ui_color_t) a pixel, VGA_UI_W per row. It is
 * off screen; vga_ui_present() shows what was drawn, at the next frame. */
extern uint8_t *vga_ui_fb;
void vga_ui_present(void);

void vga_set_mode(vga_mode_t mode);
vga_mode_t vga_get_mode(void);

/* One-chip build: a palette of 16 0x0RGB pens instead of the Workbench's
 * (the welcome screen), NULL for the Workbench's again. */
void vga_set_palette(const uint16_t *pal16);
/* Two-chip master's scanout (denise_frames.c denise_row()): true when the
 * row was the menu's (or blank, until the Amiga's first frame after it). */
bool vga_ui_row(uint32_t row, uint32_t *out, uint32_t width);

#ifdef __cplusplus
}
#endif
