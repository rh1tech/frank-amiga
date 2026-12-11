/*
 * frank-amiga — master: the settings menu's drawing, Workbench 2/3 style.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The navigation and the model are frank-dino's (ui_nav.c, ui_model.h);
 * this draws them as an Amiga prefs editor on a PAL hires screen:
 *
 *   frank-amiga  A1200  castlevania.hdf                          [screen]
 *  [x] Settings                                                  [depth]
 *  | Settings > Machine                                  A1200 castle.. |
 *  | .------------------------.  .- Model ---------------------------. |
 *  | | Model           A1200  |  |  [=] Amiga 500 (OCS, 68000)        | |
 *  | | Kickstart  aros-rom.bin|  |  [*] Amiga 1200 (AGA, 68EC020)     | |
 *  | | ...                    |  |                                    | |
 *  | '------------------------'  '------------------------------------' |
 *  | .--------------------------------------------------------------.  |
 *  | | Up/Down Move   Right Select   Esc Close        Kickstart: done |  |
 *
 * A recessed listview on the left (the current level), a framed panel on
 * the right (the focused row: MX buttons, a checkbox, a slider, a button,
 * the rows of a list), a recessed text field at the bottom (keys, and what
 * the last action did). The selection is the Workbench's blue fill with
 * black text; the pane without the focus shows it pale.
 *
 * A change redraws the whole window: the surface is the frame on screen,
 * and a full redraw is a few milliseconds.
 */

#include "ui_render.h"

#include <stdio.h>
#include <string.h>

#include "ui_nav.h"
#include "vga.h"

ui_layout_t LY;

/* ── layout ──────────────────────────────────────────────────────────── */

static int win_x, win_y, win_w, win_h;      /* the window */
static int in_x, in_y, in_w, in_h;          /* its inside */
static int path_y;                          /* the breadcrumb line */
static int list_y, list_h;                  /* both panes' box */
static int stat_y, stat_h;                  /* the status field */

void ui_compute_layout(void) {
    LY.w = UI_SURF_W;
    LY.h = UI_SURF_H;
    LY.pad = 4;
    LY.row_h = UI_FONT_H + 1;

    win_x = 8;
    win_y = UI_FONT_H + 4;
    win_w = UI_SURF_W - 16;
    win_h = UI_SURF_H - win_y - 4;
    /* the inside, as ui_window() makes it */
    const int th = UI_FONT_H + 1;
    in_x = win_x + 6;
    in_y = win_y + th + 2;
    in_w = win_w - 12;
    in_h = win_h - th - 5;

    path_y = in_y + 3;
    stat_h = UI_FONT_H + 5;
    stat_y = in_y + in_h - stat_h - 3;
    list_y = path_y + UI_FONT_H + 5;
    list_h = stat_y - 6 - list_y;

    LY.lx = in_x + 6;
    LY.lw = 37 * UI_FONT_W + 2 * LY.pad;    /* the listview */
    LY.sep_x = LY.lx + LY.lw;
    LY.rx = LY.sep_x + 10;                  /* the panel */
    LY.rw = in_x + in_w - 6 - LY.rx;

    LY.body_y = list_y + 3;
    LY.body_h = list_h - 6;
    LY.body_rows = LY.body_h / LY.row_h;
    /* the panel spends its first row on its title */
    if (LY.body_rows < 2) LY.body_rows = 2;
}

bool ui_layout_fits(void) {
    return LY.body_rows >= 6;
}

/* ── dirty tracking: anything redraws the window ─────────────────────── */

static uint8_t s_dirty;

void ui_mark_dirty(const uint8_t bits) { s_dirty |= bits; }
void ui_mark_left_row(const int vis_row) { (void)vis_row; s_dirty |= D_LEFT; }
void ui_mark_right_row(const int vis_row) { (void)vis_row; s_dirty |= D_RIGHT; }

/* ── the status field ────────────────────────────────────────────────── */

static char s_status[64];

void ui_status(const char *s) {
    snprintf(s_status, sizeof s_status, "%s", s ? s : "");
    ui_mark_dirty(D_FOOT);
}

/* ── chrome ──────────────────────────────────────────────────────────── */

void ui_draw_frame_once(void) {
    ui_fill(0, 0, LY.w, LY.h, C_BG);
}

void ui_draw_header(void) {
    char t[80];
    snprintf(t, sizeof t, "frank-amiga  %s", ui_machine_line());
    ui_screen_bar(t);
    ui_window(win_x, win_y, win_w, win_h, "Settings", true, NULL, NULL, NULL, NULL);
}

static void draw_path(void) {
    int x = in_x + 6;
    x += ui_text(x, path_y, "Settings", ui_S.depth ? C_TEXT_DIM : C_TEXT);
    for (uint8_t d = 1; d <= ui_S.depth; d++) {
        const ui_node_t *p = ui_S.lv[d].parent;
        if (!p) break;
        x += ui_text(x, path_y, " " SYM_CHEV " ", C_TEXT_DIM);
        x += ui_text(x, path_y, p->label, d == ui_S.depth ? C_TEXT : C_TEXT_DIM);
    }
}

/* ── the listview (left) ─────────────────────────────────────────────── */

static inline int row_y(const int vis_row) {
    return LY.body_y + LY.row_h * vis_row;
}

static void draw_left_row(const int vis_row) {
    ui_level_t *L = ui_cur_level();
    const int y = row_y(vis_row);
    const int idx = L->top + vis_row;
    const int x = LY.lx + 3, w = LY.lw - 6;

    const bool sel = (idx < L->nvis) && (idx == L->sel);
    ui_fill(x, y, w, LY.row_h,
            sel ? (ui_S.focus == FOCUS_LEFT ? C_SEL_BG : C_SEL_BAND) : C_PANEL);
    if (idx >= L->nvis) return;

    if (L->dyn) {
        const uint8_t r = L->vis[idx];
        const bool dim = ui_S.dyn->dim[r];
        const char *val = ui_S.dyn->value[r];
        int rw = (val && *val) ? ui_text_width(val) : 0;
        const int availw = w - 2 * LY.pad - rw - (rw ? LY.pad : 0);
        ui_text_clip_mid(x + LY.pad, y + 1, availw, ui_S.dyn->label[r],
                         dim ? C_DISABLED : C_TEXT);
        if (rw) ui_text(x + w - LY.pad - rw, y + 1, val, sel ? C_WHITE : C_TEXT_DIM);
        return;
    }

    const ui_node_t *n = &L->nodes[L->vis[idx]];
    const bool en = ui_node_enabled(n);
    const bool is_sub = (n->kind == K_SUB || n->kind == K_DYNAMIC);
    const char *val = n->kind == K_SUB ? NULL : ui_node_value_label(n);
    const int cw = is_sub ? UI_FONT_W : 0;
    /* the label keeps its width; a long value is shortened in the middle */
    const int vmax = w - 3 * LY.pad - cw - ui_text_width(n->label);
    int vw = (val && *val) ? ui_text_width(val) : 0;
    if (vw > vmax) vw = vmax > 0 ? vmax : 0;
    ui_text_clip(x + LY.pad, y + 1, w - 2 * LY.pad - vw - cw - (vw ? LY.pad : 0), n->label,
                 en ? C_TEXT : C_DISABLED);
    if (vw)
        ui_text_clip_mid(x + w - LY.pad - cw - vw, y + 1, vw, val,
                         !en ? C_DISABLED : sel ? C_WHITE : C_TEXT_DIM);
    if (is_sub)
        ui_text(x + w - LY.pad - UI_FONT_W + 2, y + 1, SYM_CHEV, en ? C_TEXT : C_DISABLED);
}

static void draw_list(void) {
    ui_fill(LY.lx, list_y, LY.lw, list_h, C_PANEL);
    ui_bevel(LY.lx, list_y, LY.lw, list_h, false);
    for (int r = 0; r < LY.body_rows; r++) draw_left_row(r);
}

/* ── the panel (right) ───────────────────────────────────────────────── */

static void panel_frame(const char *title) {
    ui_fill(LY.rx, list_y, LY.rw, list_h, C_PANEL);
    /* a ridge: GadTools' group frame */
    ui_bevel(LY.rx, list_y + 4, LY.rw, list_h - 4, false);
    ui_bevel(LY.rx + 2, list_y + 5, LY.rw - 4, list_h - 6, true);
    if (title && *title) {
        const int tw = ui_text_width(title) + 8;
        ui_fill(LY.rx + 12, list_y, tw, UI_FONT_H, C_PANEL);
        ui_text(LY.rx + 16, list_y, title, C_TEXT);
    }
}

static void draw_right(void) {
    const ui_node_t *dyn_node = ui_dyn_owner();
    const ui_node_t *n = dyn_node ? NULL : ui_cur_node();
    const char *title = dyn_node ? dyn_node->label : ui_right_title(n);
    while (title && *title == ' ') title++;
    panel_frame(title);

    const int x = LY.rx + 12, w = LY.rw - 24;
    int y = list_y + UI_FONT_H + 6;
    const bool focus = ui_S.focus == FOCUS_RIGHT;

    if (dyn_node) {
        /* a list level: what Enter does with the focused row */
        const ui_level_t *L = ui_cur_level();
        if (L->nvis) {
            const uint8_t r = L->vis[L->sel];
            ui_text_clip_mid(x, y, w, ui_S.dyn->label[r], C_TEXT);
            y += LY.row_h + 4;
        }
        for (int i = 0; ; i++) {
            const char *h = ui_dyn_hint(i);
            if (!h) break;
            ui_text_clip(x, y, w, h, C_TEXT_DIM);
            y += LY.row_h;
        }
        return;
    }
    if (!n) return;

    switch (n->kind) {
    case K_RADIO:
    case K_BOOL: {                          /* MX buttons, one an option */
        uint8_t cnt;
        const ui_option_t *os = ui_node_options(n, &cnt);
        const int32_t v = ui_node_value(n);
        const bool en = ui_node_enabled(n);
        for (uint8_t i = 0; i < cnt && i < LY.body_rows - 1; i++) {
            const int ry = y + i * (LY.row_h + 3);
            const bool sel = focus && i == ui_S.rsel;
            if (sel) ui_fill(x - 4, ry - 1, w + 8, LY.row_h + 2, C_SEL_BG);
            ui_mx(x, ry + 1, os[i].value == v);
            ui_text_clip(x + 24, ry + 1, w - 24, os[i].label, en ? C_TEXT : C_DISABLED);
        }
        break;
    }
    case K_INT: {
        /* a slider: a recessed track, a raised knob, the value */
        const int32_t v = ui_node_value(n);
        char buf[16];
        snprintf(buf, sizeof buf, "%ld", (long)v);
        const int tw = 4 * UI_FONT_W;
        const int bw = w - tw - 8, bh = 11;
        if (focus) ui_fill(x - 4, y - 2, w + 8, bh + 4, C_SEL_BG);
        ui_fill(x + 2, y, bw - 4, bh - 2, C_PANEL_ALT);
        ui_bevel(x, y - 1, bw, bh + 1, false);
        if (n->hi > n->lo) {
            const int kw = 20;
            const int kx = x + 2 + (int)((int64_t)(bw - 4 - kw) * (v - n->lo) / (n->hi - n->lo));
            ui_fill(kx + 2, y + 1, kw - 4, bh - 3, C_PANEL);
            ui_bevel(kx, y, kw, bh - 1, true);
        }
        ui_text(x + bw + 8, y, buf, C_TEXT);
        y += bh + 8;
        ui_text_clip(x, y, w, focus ? SYM_UP SYM_DOWN " adjust" : SYM_RIGHT " to adjust", C_TEXT_DIM);
        break;
    }
    case K_SUB: {
        for (int i = 0; ; i++) {
            const ui_node_t *c = ui_sub_visible_child(n, i);
            if (!c || y + LY.row_h > list_y + list_h - 4) break;
            const char *v = c->kind == K_SUB ? "" : ui_node_value_label(c);
            ui_text_clip(x, y, w / 2, c->label, C_TEXT_DIM);
            if (v && *v) ui_text_clip_mid(x + w / 2, y, w / 2, v, C_TEXT_DIM);
            y += LY.row_h;
        }
        break;
    }
    case K_DYNAMIC: {
        const char *v = ui_node_value_label(n);
        if (v && *v) { ui_text_clip_mid(x, y, w, v, C_TEXT); y += LY.row_h + 4; }
        ui_text_clip(x, y, w, SYM_RIGHT " to choose", C_TEXT_DIM);
        break;
    }
    default:
        /* an action: a button; a row that only reports, its state */
        if (n->fn) {
            const int bw = ui_text_width(n->label) + 24 < w ? ui_text_width(n->label) + 24 : w;
            ui_button(x, y, bw, UI_FONT_H + 5, n->label, false);
            y += UI_FONT_H + 10;
        }
        if (n->vlabel) ui_text_clip_mid(x, y, w, n->vlabel(), C_TEXT_DIM);
        break;
    }
}

/* ── the status field ────────────────────────────────────────────────── */

static void draw_status(void) {
    const int x = in_x + 6, w = in_w - 12;
    ui_fill(x, stat_y, w, stat_h, C_PANEL);
    ui_bevel(x, stat_y, w, stat_h, false);
    const ui_node_t *fn_ = ui_cur_level()->dyn ? NULL : ui_cur_node();
    const bool int_pane = (ui_S.focus == FOCUS_RIGHT) && fn_ && fn_->kind == K_INT;
    const char *hint = (ui_S.focus == FOCUS_LEFT)
        ? (ui_S.depth == 0 ? SYM_UP SYM_DOWN " Move   " SYM_RIGHT " Select   Esc Close"
                           : SYM_UP SYM_DOWN " Move   " SYM_RIGHT " Select   " SYM_LEFT " Back   F12 Close")
        : int_pane ? SYM_UP SYM_DOWN " Adjust   " SYM_LEFT " Back"
                   : SYM_UP SYM_DOWN " Move   " SYM_ENTER " Change   " SYM_LEFT " Back";
    const int hx = ui_text(x + 8, stat_y + 3, hint, C_TEXT);
    if (s_status[0]) {
        const int avail = w - hx - 32;
        const int sw = ui_text_width(s_status);
        const int ww = sw < avail ? sw : avail;
        if (ww > 6 * UI_FONT_W)
            ui_text_clip(x + w - 8 - ww, stat_y + 3, ww, s_status, C_WHITE);
    }
}

/* ── flush ───────────────────────────────────────────────────────────── */

void ui_flush_dirty(void) {
    if (!s_dirty) return;
    ui_fill(0, 0, LY.w, LY.h, C_BG);        /* the screen, then the window on it */
    ui_draw_header();
    draw_path();
    draw_list();
    draw_right();
    draw_status();
    s_dirty = 0;
    vga_ui_present();
}
