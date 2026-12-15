/*
 * frank-amiga — what the menu screens share: the page (header with the logo,
 * footer), the Topaz letters of the logo and the titles, the status line.
 *
 *   header    0..51    FRANK AMIGA, the board and the version
 *   body      52..427
 *   footer    428..479 the buttons; the status line right of them
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ui_core.h"

#define PG_HEADER_H 52
#define PG_FOOTER_Y UI_FOOTER_Y
#define PG_MARGIN 24
#define PG_BODY_RECT 0, PG_HEADER_H, 640, PG_FOOTER_Y - PG_HEADER_H
#define PG_FOOTER_RECT 0, PG_FOOTER_Y + 1, 640, 480 - PG_FOOTER_Y - 1
#define PG_HINT_Y (PG_FOOTER_Y + 13)

/* Topaz (the Workbench's font, the old menus' ui_font) at scale x scale a
 * pixel, each stroke a pixel wider as the Amiga draws it; rows: a ramp index
 * per glyph row (10, a gradient down the letters) or NULL for c; shadow: a
 * palette index for a drop shadow, -1 none. The x after it. */
int topaz_width(const char *s, int scale);
int topaz_draw(int x, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow);
void topaz_draw_center(int cx, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow);
/* The gradients: white to grey (FRANK), the orange (AMIGA, the titles) */
extern const uint8_t pg_rows_white[10], pg_rows_orange[10];

/* The header, an empty body and the footer bar, into the current target */
void pg_draw_page(void);
/* A screen's title (SETTINGS, FILES) in the body's top left */
void pg_draw_title(const char *t);
/* "M2  ·  v1.02" and "504 / 126 / 126 MHz" */
const char *pg_board_version(void);
const char *pg_clocks(void);

/* The status line: what the last action said, at the footer's right (drawn by
 * pg_draw_status, into the current target) */
void pg_set_status(const char *s);
const char *pg_status(void);
void pg_draw_status(void);

/* A requester's card (dialog.c): drawn in the middle of the back layer with
 * its title (NULL: none), text ('\n' breaks lines) and room for n buttons;
 * the buttons, sel filled; shown */
typedef struct { int x, y, w, h, btn_y; } card_t;
card_t card_draw(const char *title, const char *text, const char *const *btns, int n);
void card_buttons(const card_t *c, const char *const *btns, int n, int sel);
void card_show(const card_t *c);
