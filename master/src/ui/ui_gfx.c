/*
 * frank-dino — an RP2350B acting as the whole machine around a real Z80
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * pico-speccy's OSD rasteriser, from its src/ui/UiGfx.cpp, with the
 * Profi DS80 packed-pair backend removed and the C++ taken off. See
 * ui_gfx.h for what that cost and why nothing else changed.
 */

#include "ui_gfx.h"

#include <stdio.h>
#include <string.h>

bool ui_rounded = true;

/* ── pixels ──────────────────────────────────────────────────────────── */

static inline uint8_t *fb_row(const int y) { return &vga_ui_fb[y * VGA_UI_W]; }

void ui_px(const int x, const int y, const ui_color_t c) {
    if (x < 0 || y < 0 || x >= UI_SURF_W || y >= UI_SURF_H) return;
    fb_row(y)[x] = (uint8_t)c;
}

void ui_hline(int x, const int y, int w, const ui_color_t c) {
    if (y < 0 || y >= UI_SURF_H || w <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (x + w > UI_SURF_W) w = UI_SURF_W - x;
    if (w <= 0) return;
    memset(&fb_row(y)[x], (uint8_t)c, (size_t)w);
}

void ui_vline(const int x, int y, int h, const ui_color_t c) {
    if (y < 0) { h += y; y = 0; }
    if (y + h > UI_SURF_H) h = UI_SURF_H - y;
    for (int i = 0; i < h; i++) ui_px(x, y + i, c);
}

void ui_fill(const int x, int y, const int w, int h, const ui_color_t c) {
    if (y < 0) { h += y; y = 0; }
    if (y + h > UI_SURF_H) h = UI_SURF_H - y;
    for (int i = 0; i < h; i++) ui_hline(x, y + i, w, c);
}

void ui_frame(const int x, const int y, const int w, const int h, const ui_color_t c) {
    if (w <= 0 || h <= 0) return;
    ui_hline(x, y, w, c);
    ui_hline(x, y + h - 1, w, c);
    ui_vline(x, y, h, c);
    ui_vline(x + w - 1, y, h, c);
}

/* ── text ────────────────────────────────────────────────────────────── */

/* frank-amiga: emboldened, Topaz-style: each pixel also to its right. */
static void glyph(const int x, const int y, const char ch, const ui_color_t ink) {
    const uint8_t *g = ui_glyph(ch);
    for (int r = 0; r < UI_FONT_H; r++) {
        const uint8_t bits = (uint8_t)(g[r] | g[r] >> 1);
        if (!bits) continue;
        for (int b = 0; b < 6; b++) {
            if (!(bits & (0x20 >> b))) continue;
            ui_px(x + b, y + r, ink);
        }
    }
}

int ui_text_width(const char *s) {
    if (!s) return 0;
    return (int)strlen(s) * ui_glyph_w();
}

int ui_text(const int x, const int y, const char *s, const ui_color_t ink) {
    if (!s) return 0;
    const int adv = ui_glyph_w();
    int cx = x;
    for (; *s; ++s) {
        if (cx >= UI_SURF_W) break;
        if (*s != ' ') glyph(cx, y, *s, ink);   /* space costs nothing to draw */
        cx += adv;
    }
    return cx - x;
}

int ui_text_clip(const int x, const int y, const int maxw, const char *s,
                 const ui_color_t ink) {
    if (!s || maxw <= 0) return 0;
    const int adv  = ui_glyph_w();
    const int fits = maxw / adv;
    const int len  = (int)strlen(s);
    if (len <= fits) return ui_text(x, y, s, ink);
    /* Truncate and mark it: two dots cost one cell each, so keep fits-2. */
    int keep = fits - 2;
    if (keep < 0) keep = 0;
    int cx = x;
    for (int i = 0; i < keep; i++, cx += adv)
        if (s[i] != ' ') glyph(cx, y, s[i], ink);
    for (int i = 0; i < 2 && cx < x + maxw; i++, cx += adv) glyph(cx, y, '.', ink);
    return cx - x;
}

int ui_text_clip_mid(const int x, const int y, const int maxw, const char *s,
                     const ui_color_t ink) {
    if (!s || maxw <= 0) return 0;
    const int fits = maxw / ui_glyph_w();
    const int len  = (int)strlen(s);
    if (len <= fits || fits < 8) return ui_text_clip(x, y, maxw, s, ink);
    const int tail = (fits - 2) / 2 < 12 ? (fits - 2) / 2 : 12;
    const int head = fits - 2 - tail;
    char buf[128];
    snprintf(buf, sizeof buf, "%.*s..%s", head, s, s + len - tail);
    return ui_text(x, y, buf, ink);
}

/* ── widgets ─────────────────────────────────────────────────────────── */

void ui_radio(const int x, const int y, const bool on,
              const ui_color_t ink, const ui_color_t accent) {
    const int w = 5, h = 5;
    ui_hline(x + 1, y,         w - 2, ink);
    ui_hline(x + 1, y + h - 1, w - 2, ink);
    ui_fill (x,         y + 1, 1, h - 2, ink);
    ui_fill (x + w - 1, y + 1, 1, h - 2, ink);
    if (on) ui_fill(x + 1, y + 1, w - 2, h - 2, accent);
}

int ui_radio_w(void) { return 5; }

void ui_chevron(const int x, const int y, const ui_color_t c) {
    for (int i = 0; i < 4; i++) {
        ui_fill(x + i, y + i,     1, 1, c);
        ui_fill(x + i, y + 6 - i, 1, 1, c);
    }
}

int ui_chevron_w(void) { return 4; }

/*
 * Corner cut-back table for r<=4: how many pixels to inset on each of
 * the first r rows. Quarter-circle-ish -- the outermost row cuts deepest
 * so the curve actually reads at this size.
 */
static const uint8_t kCorner[5] = { 0, 1, 1, 2, 4 };

static inline int corner_cut(const int i, const int h, const int r) {
    if (i < r)      return kCorner[r - i];
    if (i >= h - r) return kCorner[r - (h - 1 - i)];
    return 0;
}

void ui_round_rect(const int x, const int y, const int w, const int h, int r,
                   const ui_color_t border, const ui_color_t fill_c) {
    if (w <= 0 || h <= 0) return;
    if (!ui_rounded) r = 0;
    if (r > 4) r = 4;
    for (int i = 0; i < h; i++) {
        const int cut = corner_cut(i, h, r);
        ui_hline(x + cut, y + i, w - 2 * cut, fill_c);
    }
    /*
     * Border. In the corner region each row's segment stretches to the
     * deeper cut of its neighbouring row, so the steps CONNECT into a
     * curve instead of leaving single pixels with gaps between them.
     */
    for (int i = 0; i < h; i++) {
        const int cut = corner_cut(i, h, r);
        if (i == 0 || i == h - 1) {
            ui_hline(x + cut, y + i, w - 2 * cut, border);
            continue;
        }
        const int above = corner_cut(i - 1, h, r);
        const int below = corner_cut(i + 1, h, r);
        const int adj   = above > below ? above : below;
        const int wseg  = (adj > cut) ? (adj - cut + 1) : 1;
        ui_fill(x + cut, y + i, wseg, 1, border);
        ui_fill(x + w - cut - wseg, y + i, wseg, 1, border);
    }
}

void ui_round_rect_border(const int x, const int y, const int w, const int h, int r,
                          const ui_color_t border, const ui_color_t outside) {
    if (w <= 0 || h <= 0) return;
    if (!ui_rounded) r = 0;
    if (r > 4) r = 4;
    for (int i = 0; i < h; i++) {
        const int cut = corner_cut(i, h, r);
        if (cut) {                              /* clear the outside of the curve */
            ui_fill(x, y + i, cut, 1, outside);
            ui_fill(x + w - cut, y + i, cut, 1, outside);
        }
        if (i == 0 || i == h - 1) {
            ui_hline(x + cut, y + i, w - 2 * cut, border);
            continue;
        }
        const int above = corner_cut(i - 1, h, r);
        const int below = corner_cut(i + 1, h, r);
        const int adj   = above > below ? above : below;
        const int wseg  = (adj > cut) ? (adj - cut + 1) : 1;
        ui_fill(x + cut, y + i, wseg, 1, border);
        ui_fill(x + w - cut - wseg, y + i, wseg, 1, border);
    }
}

/* ZX rainbow: four slanted bands, 11x9 logical px. */
void ui_rainbow(const int x, const int y) {
    for (int r = 0; r < 9; r++) {
        for (int c = 0; c < 11; c++) {
            const int k = c + (8 - r) / 3;
            const ui_color_t col = (k < 3) ? C_ACCENT : (k < 6) ? C_ICON_Y
                                 : (k < 9) ? C_ICON_R : C_ICON_C;
            ui_fill(x + c, y + r, 1, 1, col);
        }
    }
}

int ui_rainbow_w(void) { return 11; }

/* ── frank-amiga: Workbench 2/3 imagery ─────────────────────────────── */

/* A bevel box: raised (shine top/left, shadow bottom/right) or recessed.
 * Left and right edges are two pixels wide, as GadTools draws them on a
 * hires screen so that they look as thick as the top and bottom. */
void ui_bevel(const int x, const int y, const int w, const int h, const bool raised) {
    if (w < 4 || h < 2) return;
    const ui_color_t lt = raised ? C_WHITE : C_SHADOW;
    const ui_color_t dk = raised ? C_SHADOW : C_WHITE;
    ui_hline(x, y, w - 1, lt);
    ui_vline(x, y, h - 1, lt);
    ui_vline(x + 1, y, h - 1, lt);
    ui_hline(x + 1, y + h - 1, w - 1, dk);
    ui_vline(x + w - 1, y, h, dk);
    ui_vline(x + w - 2, y + 1, h - 1, dk);
}

/* A raised button with its label centred; `sel` fills it blue. */
void ui_button(const int x, const int y, const int w, const int h, const char *label,
               const bool sel) {
    ui_fill(x + 2, y + 1, w - 4, h - 2, sel ? C_SEL_BG : C_PANEL);
    ui_bevel(x, y, w, h, !sel);
    const int tw = ui_text_width(label);
    ui_text(x + (w - tw) / 2, y + (h - UI_FONT_H) / 2 + 1, label, C_TEXT);
}

/* The window's close gadget (a box in a box) at x, title bar height h. */
static void close_gadget(const int x, const int y, const int h, const ui_color_t fill) {
    const int w = 18;
    ui_fill(x, y, w, h, fill);
    ui_bevel(x, y, w, h, true);
    ui_fill(x + 6, y + 3, 6, h - 6, C_WHITE);
    ui_frame(x + 6, y + 3, 6, h - 6, C_SHADOW);
}

/* The depth gadget: two overlapping boxes, the front one white. */
static void depth_gadget(const int x, const int y, const int h, const ui_color_t fill) {
    const int w = 22;
    ui_fill(x, y, w, h, fill);
    ui_bevel(x, y, w, h, true);
    ui_frame(x + 5, y + 2, 9, h - 5, C_SHADOW);
    ui_fill(x + 9, y + 4, 9, h - 5, C_WHITE);
    ui_frame(x + 9, y + 4, 9, h - 5, C_SHADOW);
}

/* A Workbench window: frame, title bar (blue while active) with its close
 * and depth gadgets and the title, grey inside. Returns the inner box. */
void ui_window(const int x, const int y, const int w, const int h, const char *title,
               const bool active, int *ix, int *iy, int *iw, int *ih) {
    const int th = UI_FONT_H + 1;               /* title bar */
    const ui_color_t border = active ? C_SEL_BG : C_PANEL;
    ui_fill(x, y, w, h, border);
    ui_bevel(x, y, w, h, true);
    close_gadget(x, y, th, border);
    depth_gadget(x + w - 22, y, th, border);
    ui_bevel(x + 18, y, w - 40, th, true);
    if (title) ui_text_clip(x + 24, y + 1, w - 70, title, active ? C_TEXT : C_TEXT_DIM);
    /* the inner frame: borders of 4 px left/right, 2 px at the bottom */
    const int bx = x + 4, by = y + th, bw = w - 8, bh = h - th - 2;
    ui_fill(bx, by, bw, bh, C_PANEL);
    ui_bevel(bx - 2, by, bw + 4, bh + 1, false);
    if (ix) *ix = bx + 2;
    if (iy) *iy = by + 2;
    if (iw) *iw = bw - 4;
    if (ih) *ih = bh - 3;
}

/* The screen's title bar: white, its text black, a depth gadget right. */
void ui_screen_bar(const char *title) {
    const int h = UI_FONT_H + 1;
    ui_fill(0, 0, UI_SURF_W, h, C_WHITE);
    ui_hline(0, h, UI_SURF_W, C_SHADOW);
    ui_text(6, 1, title, C_TEXT);
    depth_gadget(UI_SURF_W - 22, 0, h, C_WHITE);
}

/* GadTools' cycle glyph (a loop with an arrow) and its separator. */
void ui_cycle_glyph(const int x, const int y, const ui_color_t c) {
    ui_hline(x + 2, y, 6, c);
    ui_vline(x, y + 2, 5, c);
    ui_vline(x + 1, y + 1, 7, c);
    ui_hline(x + 2, y + 8, 6, c);
    ui_vline(x + 8, y + 1, 2, c);
    ui_vline(x + 9, y + 1, 2, c);
    ui_hline(x + 6, y + 3, 6, c);      /* the arrowhead */
    ui_hline(x + 7, y + 4, 4, c);
    ui_hline(x + 8, y + 5, 2, c);
}

/* A checkmark, 12x8. */
void ui_checkmark(const int x, const int y, const ui_color_t c) {
    static const uint16_t rows[8] = {
        0x003, 0x006, 0x00C, 0x018, 0xC30, 0x660, 0x3C0, 0x180,
    };
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 12; b++)
            if (rows[r] & (0x800 >> b)) ui_px(x + b, y + r, c);
}

/* GadTools' MX (radio) knob, 16x9: raised; chosen, recessed with a dot. */
void ui_mx(const int x, const int y, const bool on) {
    ui_fill(x + 2, y + 1, 12, 7, C_PANEL);
    ui_bevel(x, y, 16, 9, !on);
    if (on) ui_fill(x + 5, y + 3, 6, 3, C_SHADOW);
}
