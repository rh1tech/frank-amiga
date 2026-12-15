/*
 * frank-amiga — what the menu screens share (see page.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "page.h"
#include "pico/stdlib.h"
#include "frank/platform.h"

#include <stdio.h>
#include <string.h>

#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"
#include "ui_font.h"

/* ---- Topaz ---- */

const uint8_t pg_rows_white[10] = {RAMP_CHROME + 15, RAMP_CHROME + 15, RAMP_CHROME + 15, RAMP_CHROME + 14,
                                   RAMP_CHROME + 13, RAMP_CHROME + 12, RAMP_CHROME + 11, RAMP_CHROME + 10,
                                   RAMP_CHROME + 10, RAMP_CHROME + 10};
const uint8_t pg_rows_orange[10] = {RAMP_ACCENT + 15, RAMP_ACCENT + 15, RAMP_ACCENT + 15, RAMP_ACCENT + 15,
                                    RAMP_ACCENT + 14, RAMP_ACCENT + 13, RAMP_ACCENT + 12, RAMP_ACCENT + 11,
                                    RAMP_ACCENT + 11, RAMP_ACCENT + 11};

/* a glyph's ink: its 6 columns (bit 5 the leftmost), each stroke widened by
 * a pixel to the right as Topaz is drawn: 7 columns, 8 the cell */
static inline uint8_t ink(uint8_t r) { return (uint8_t)((r << 1) | r); }   /* bit 6 leftmost */

int topaz_width(const char *s, int scale) {
    int n = (int)strlen(s);
    return n ? (n * UI_FONT_W - 1) * scale : 0;
}

static void glyph(int x, int y, char ch, int scale, uint8_t c, const uint8_t *rows) {
    const uint8_t *g = ui_glyph(ch);
    for (int j = 0; j < UI_FONT_H; j++) {
        const uint8_t r = ink(g[j]);
        if (!r) continue;
        const uint8_t col = rows ? rows[j] : c;
        for (int i = 0; i < 7; i++)
            if (r & (0x40 >> i)) gfx_fill(x + i * scale, y + j * scale, scale, scale, col);
    }
}

int topaz_draw(int x, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow) {
    if (shadow >= 0) {
        int sx = x + scale;
        for (const char *p = s; *p; p++, sx += UI_FONT_W * scale) glyph(sx, y + scale, *p, scale, (uint8_t)shadow, NULL);
    }
    for (const char *p = s; *p; p++, x += UI_FONT_W * scale) glyph(x, y, *p, scale, c, rows);
    return x;
}

void topaz_draw_center(int cx, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow) {
    topaz_draw(cx - topaz_width(s, scale) / 2, y, s, scale, c, rows, shadow);
}

/* ---- the page ---- */

const char *pg_board_version(void) {
    static char buf[48];
    snprintf(buf, sizeof buf, "%s  \xC2\xB7  v%s", FRANK_BOARD_ID, FW_VERSION);
    return buf;
}

/* clk_sys and what the QMI divides it by for the flash (M0) and the PSRAM (M1) */
const char *pg_clocks(void) {
    static char buf[48];
    const unsigned sys = (unsigned)(clock_get_hz(clk_sys) / 1000000u);
    const unsigned fd = (qmi_hw->m[0].timing & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB;
    const unsigned pd = (qmi_hw->m[1].timing & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB;
    snprintf(buf, sizeof buf, "%u / %u / %u MHz", sys, pd ? sys / pd : 0, fd ? sys / fd : 0);
    return buf;
}

void pg_draw_page(void) {
    gfx_fill(0, 0, GFX_W, PG_HEADER_H, C_BAR);
    gfx_fill(0, PG_HEADER_H - 2, GFX_W, 2, C_RED);
    gfx_fill(0, PG_HEADER_H, GFX_W, PG_FOOTER_Y - PG_HEADER_H, C_BG);
    gfx_fill(0, PG_FOOTER_Y, GFX_W, GFX_H - PG_FOOTER_Y, C_BAR);
    gfx_hline(0, PG_FOOTER_Y, GFX_W, C_DIVIDER);
    /* the logo: FRANK in white, AMIGA in Workbench orange, Topaz */
    const int x = topaz_draw(PG_MARGIN, 11, "FRANK", 3, 0, pg_rows_white, C_BLACK);
    topaz_draw(x + 12, 11, "AMIGA", 3, 0, pg_rows_orange, C_BLACK);
    const char *right = pg_board_version();
    text_level_max(9);
    text_draw(&font_small, GFX_W - PG_MARGIN - text_width(&font_small, right, -1), 31, right, RAMP_CHROME);
    text_level_max(15);
}

void pg_draw_title(const char *t) {
    topaz_draw(PG_MARGIN, 64, t, 2, 0, pg_rows_orange, C_BLACK);
}

/* ---- the status line ---- */

static char status[80];

void pg_set_status(const char *s) { snprintf(status, sizeof status, "%s", s ? s : ""); }
const char *pg_status(void) { return status; }

void pg_draw_status(void) {
    if (!status[0]) return;
    text_level_max(12);
    text_draw(&font_small, GFX_W - PG_MARGIN - text_width(&font_small, status, -1), PG_HINT_Y + 18, status,
              RAMP_CHROME);
    text_level_max(15);
}
