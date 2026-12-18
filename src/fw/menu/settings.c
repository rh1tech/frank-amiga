/*
 * frank-amiga — the settings screen (F12) in frank-nes's look, over the
 * settings tree of ui_tree.cpp (ui_model.h): the root's entries on the left,
 * the chosen one's items on the right, a choice changed in place (◀ ▶), an
 * action run, a list (the Kickstarts, the disks) opened in the right pane.
 *
 *   header    0..51    the logo
 *   title     52..91   SETTINGS
 *   left      14..203  the root's entries
 *   right     220..615 the items, or a list
 *   footer    428..479 the buttons, the status line
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>

#include "ui_host.h"
#include "ui_model.h"
#include "ui_nav.h"

#include "page.h"

#define CAT_X 24
#define CAT_W 180
#define TOP_Y 100
#define CAT_H 34
#define ITEM_X 230
#define ITEM_W (640 - 24 - ITEM_X)
#define ITEM_H 34
#define LIST_Y 104
#define LIST_H 26
#define LIST_ROWS 12
#define MAX_ITEMS 16

const ui_option_t ui_opt_offon[2] = {{"Off", 0, NULL}, {"On", 1, NULL}};

/* ---- the rows a dynamic level builds (ui_model.h), as ui_nav.c had them ---- */

void ui_dyn_clear(ui_dynrows_t *d) { d->n = 0; d->focus_set = false; }

static bool reopen_req;
void ui_dyn_reopen(void) { reopen_req = true; }

void ui_dyn_add(ui_dynrows_t *d, const char *lbl, const char *val, const int32_t tag, const bool dimmed) {
    if (d->n >= UI_DYN_MAX_ROWS) return;
    snprintf(d->label[d->n], UI_DYN_LABEL_LEN, "%s", lbl ? lbl : "");
    snprintf(d->value[d->n], UI_DYN_VALUE_LEN, "%s", val ? val : "");
    d->tag[d->n] = tag;
    d->dim[d->n] = dimmed;
    d->n++;
}

void ui_dyn_focus_tag(ui_dynrows_t *d, const int32_t tag) {
    d->focus_tag = tag;
    d->focus_set = true;
}

/* ---- state ---- */

static const ui_node_t *root;
static int nroot;
static int cat;                                  /* the root entry chosen */
static int item;                                 /* the item chosen (visible index) */
static enum { F_CATS, F_ITEMS, F_LIST } focus;
static const ui_node_t *items[MAX_ITEMS];
static int nitems;
static const ui_node_t *list_node;               /* the dynamic level open */
static ui_dynrows_t *dyn;
static int list_sel, list_top;
static bool quit;

void ui_request_close(void) { quit = true; }
bool ui_menu_available(void) { return true; }

static bool visible(const ui_node_t *n) { return !n->visible || n->visible(); }

static void build_items(void) {
    nitems = 0;
    const ui_node_t *c = &root[cat];
    if (c->kind != K_SUB) return;
    for (int i = 0; i < c->count && nitems < MAX_ITEMS; i++)
        if (visible(&c->kids[i])) items[nitems++] = &c->kids[i];
    if (item >= nitems) item = nitems ? nitems - 1 : 0;
}

/* ---- drawing ---- */

#define ARROW_R "\xE2\x96\xB6"   /* ▶ */
#define ARROW_L "\xE2\x97\x80"   /* ◀ */

/* The value of an item, right-aligned in the row at y; its width at most w */
static void draw_value(const ui_node_t *n, int y, bool chosen, int w) {
    const int rx = ITEM_X + ITEM_W;
    const bool on = chosen && focus == F_ITEMS;
    const uint8_t ramp = !ui_node_enabled(n) ? RAMP_MUTED : on ? RAMP_ONSEL : RAMP_TEXT;
    char buf[48];
    switch (n->kind) {
    case K_RADIO:
    case K_BOOL: {
        /* the option's full name where it fits, its short one where not */
        uint8_t cnt;
        const ui_option_t *o = ui_node_options(n, &cnt);
        const char *v = "";
        const int32_t val = ui_node_value(n);
        for (int i = 0; i < cnt; i++)
            if (o[i].value == val) v = text_width(&font_bold, o[i].label, -1) <= w - 60 || !o[i].slabel ? o[i].label : o[i].slabel;
        const int aw = text_width(&font_bold, ARROW_R, -1);
        if (on) {
            text_draw(&font_bold, rx - aw, y + 22, ARROW_R, ramp);
            const int vw = text_width(&font_bold, v, -1);
            const int x = rx - aw - 10 - (vw < w - 60 ? vw : w - 60);
            text_draw_fit(&font_bold, x, y + 22, w - 60, v, ramp);
            text_draw(&font_bold, x - 10 - aw, y + 22, ARROW_L, ramp);
        } else {
            const int vw = text_width(&font_bold, v, -1);
            text_draw_fit(&font_bold, rx - (vw < w ? vw : w), y + 22, w, v, ramp);
        }
        break;
    }
    case K_INT: {
        const int v = (int)ui_node_value(n), range = n->hi - n->lo;
        int x = rx;
        if (range > 0 && n->lo >= 0 && n->lo <= 1 && n->hi <= 16) {   /* a bar: a segment a step from 1 */
            const int seg = 11, gap = 3, segs = n->hi;
            x = rx - segs * (seg + gap) + gap;
            for (int i = 0; i < segs; i++) {
                const bool lit = i < v;
                const uint8_t c = lit ? (on ? C_WHITE : C_RED) : (on ? C_SEL_DIM : C_DIVIDER);
                gfx_fill(x + i * (seg + gap), y + 11, seg, 12, c);
            }
            x -= 12;
        } else if (on) {
            const int aw = text_width(&font_bold, ARROW_R, -1);
            text_draw(&font_bold, rx - aw, y + 22, ARROW_R, ramp);
            x = rx - aw - 10;
        }
        snprintf(buf, sizeof buf, "%d", v);
        const int bw = text_width(&font_bold, buf, -1);
        text_draw(&font_bold, x - bw, y + 22, buf, ramp);
        if (on && !(range > 0 && n->lo >= 0 && n->lo <= 1 && n->hi <= 16)) text_draw(&font_bold, x - bw - 10 - text_width(&font_bold, ARROW_L, -1), y + 22, ARROW_L, ramp);
        break;
    }
    case K_ACTION:
    case K_DYNAMIC:
    case K_PAGE:
    case K_SUB: {
        const char *v = n->vlabel ? n->vlabel() : "";
        const int aw = text_width(&font_bold, ARROW_R, -1);
        const int vw = text_width(&font_bold, v, -1);
        const int fit = w - aw - 12;
        if (v[0]) text_draw_fit(&font_bold, rx - aw - 12 - (vw < fit ? vw : fit), y + 22, fit, v, on ? ramp : RAMP_MUTED);
        text_draw(&font_bold, rx - aw, y + 22, ARROW_R, on ? ramp : RAMP_MUTED);
        break;
    }
    }
}

static void draw_items(void) {
    for (int i = 0; i < nitems; i++) {
        const ui_node_t *n = items[i];
        const int y = TOP_Y + i * ITEM_H;
        const bool chosen = focus == F_ITEMS && i == item;
        if (chosen) gfx_round_rect(ITEM_X - 10, y, ITEM_W + 20, ITEM_H - 4, 8, RAMP_SEL);
        const uint8_t ramp = !ui_node_enabled(n) ? RAMP_MUTED : chosen ? RAMP_ONSEL : RAMP_TEXT;
        const int lw = text_draw(&font_body, ITEM_X, y + 20, n->label, ramp) - ITEM_X;
        draw_value(n, y - 2, chosen, ITEM_W - lw - 20);
    }
}

static void draw_list(void) {
    /* where it is: the entry, the item */
    char path[96];
    snprintf(path, sizeof path, "%s  /  %s", root[cat].label, list_node->label);
    text_draw(&font_small, ITEM_X, LIST_Y - 10, path, RAMP_ACCENT);
    if (dyn->n == 0) {
        text_draw(&font_body, ITEM_X, LIST_Y + 20, "Nothing here: no card, or an empty folder", RAMP_MUTED);
        return;
    }
    for (int r = 0; r < LIST_ROWS && list_top + r < dyn->n; r++) {
        const int i = list_top + r, y = LIST_Y + r * LIST_H;
        const bool chosen = i == list_sel;
        if (chosen) gfx_round_rect(ITEM_X - 10, y, ITEM_W + 20, LIST_H - 2, 7, RAMP_SEL);
        const uint8_t ramp = dyn->dim[i] ? RAMP_MUTED : chosen ? RAMP_ONSEL : RAMP_TEXT;
        int vw = 0;
        if (dyn->value[i][0]) {
            vw = text_width(&font_small, dyn->value[i], -1);
            text_draw(&font_small, ITEM_X + ITEM_W - vw, y + 17, dyn->value[i], chosen ? RAMP_ONSEL : RAMP_ACCENT);
            vw += 12;
        }
        text_draw_fit(&font_body, ITEM_X, y + 17, ITEM_W - vw, dyn->label[i], ramp);
    }
    if (dyn->n > LIST_ROWS) {   /* the scroll bar */
        const int tx = ITEM_X + ITEM_W + 14, ty = LIST_Y, th = LIST_ROWS * LIST_H - 2;
        gfx_fill(tx, ty, 2, th, C_DIVIDER);
        int h = th * LIST_ROWS / dyn->n;
        if (h < 16) h = 16;
        gfx_fill(tx, ty + (th - h) * list_top / (dyn->n - LIST_ROWS), 2, h, C_GREY_MID);
    }
}

static void draw_footer(void) {
    ui_back_restore(PG_FOOTER_RECT);
    int x = PG_MARGIN;
    const int y = PG_HINT_Y;
    switch (focus) {
    case F_CATS:
        x = ui_hint(x, y, UI_BTN_A, root[cat].kind == K_SUB ? "Open" : "Do it");
        x = ui_hint(x, y, UI_BTN_B, "Done");
        break;
    case F_ITEMS: {
        const ui_node_t *n = nitems ? items[item] : NULL;
        if (n && (n->kind == K_RADIO || n->kind == K_BOOL || n->kind == K_INT))
            x = ui_hint(x, y, UI_BTN_LEFT | UI_BTN_RIGHT, "Change");
        else if (n)
            x = ui_hint(x, y, UI_BTN_A, n->kind == K_DYNAMIC ? "Choose" : "Do it");
        x = ui_hint(x, y, UI_BTN_B, "Back");
        break;
    }
    case F_LIST:
        x = ui_hint(x, y, UI_BTN_A, "Choose");
        x = ui_hint(x, y, UI_BTN_B, "Back");
        break;
    }
    (void)x;
    pg_draw_status();
}

static void draw_body(void) {
    gfx_target(ui_back);
    ui_back_restore(PG_BODY_RECT);
    pg_draw_title("SETTINGS");
    for (int i = 0; i < nroot; i++) {
        const int y = TOP_Y + i * CAT_H;
        uint8_t ramp = RAMP_TEXT;
        if (i == cat) {
            gfx_round_rect(CAT_X - 10, y, CAT_W, CAT_H - 4, 8, focus == F_CATS ? RAMP_SEL : RAMP_CARD);
            ramp = focus == F_CATS ? RAMP_ONSEL : RAMP_ONCARD;
        }
        text_draw_fit(&font_bold, CAT_X, y + 20, CAT_W - 20, root[i].label, ramp);
    }
    gfx_fill(ITEM_X - 24, TOP_Y, 1, PG_FOOTER_Y - TOP_Y - 20, C_DIVIDER);
    if (focus == F_LIST) draw_list();
    else draw_items();
    draw_footer();
}

static void show(void) {
    draw_body();
    ui_hal_wait_vblank();
    ui_copy_rect(PG_BODY_RECT);
    ui_copy_rect(PG_FOOTER_RECT);
}

/* ui_render.h's, for the settings tree (ui_tree.cpp) */
void ui_status(const char *s);
void ui_flush_dirty(void);
void ui_mark_dirty(uint8_t bits);

/* the status line, said now (an action's work is about to start) */
void ui_status(const char *s) {
    pg_set_status(s);
    gfx_target(ui_back);
    draw_footer();
    ui_copy_rect(PG_FOOTER_RECT);
}

void ui_flush_dirty(void) {
    gfx_target(ui_back);
    draw_footer();
    ui_copy_rect(PG_FOOTER_RECT);
}

void ui_mark_dirty(uint8_t bits) { (void)bits; }

/* ---- doing ---- */

static void open_list(const ui_node_t *n) {
    list_node = n;
    ui_dyn_clear(dyn);
    if (n->build) n->build(dyn);
    list_sel = 0;
    if (dyn->focus_set)
        for (int i = 0; i < dyn->n; i++)
            if (dyn->tag[i] == dyn->focus_tag) list_sel = i;
    list_top = list_sel - LIST_ROWS / 2;
    if (list_top > dyn->n - LIST_ROWS) list_top = dyn->n - LIST_ROWS;
    if (list_top < 0) list_top = 0;
    focus = F_LIST;
}

static void step(const ui_node_t *n, int d) {
    if (!ui_node_enabled(n)) return;
    if (n->kind == K_RADIO || n->kind == K_BOOL) {
        uint8_t cnt;
        const ui_option_t *o = ui_node_options(n, &cnt);
        if (!cnt) return;
        int at = 0;
        const int32_t v = ui_node_value(n);
        for (int i = 0; i < cnt; i++) if (o[i].value == v) at = i;
        at = (at + d + cnt) % cnt;
        ui_node_set_value(n, o[at].value);
    } else if (n->kind == K_INT) {
        int v = (int)ui_node_value(n) + d * (n->step ? n->step : 1);
        if (v < n->lo) v = n->lo;
        if (v > n->hi) v = n->hi;
        ui_node_set_value(n, v);
    }
}

/* Enter on an item (or a root entry that is no folder) */
static void activate(const ui_node_t *n) {
    if (!ui_node_enabled(n)) return;
    switch (n->kind) {
    case K_RADIO: case K_BOOL: case K_INT: step(n, +1); break;
    case K_ACTION: case K_PAGE: if (n->fn) n->fn(); break;
    case K_DYNAMIC: open_list(n); break;
    default: break;
    }
}

void ui_menu_run(void) {
    root = ui_root_nodes();
    nroot = ui_root_count();
    dyn = (ui_dynrows_t *)ui_host_psram_dyn(sizeof(ui_dynrows_t));
    quit = false;
    focus = F_CATS;
    item = 0;
    if (cat >= nroot) cat = 0;
    pg_set_status("");
    build_items();

    theme_load_palette();
    gfx_target(ui_bg);
    pg_draw_page();
    gfx_target(ui_back);
    memcpy(ui_back, ui_bg, GFX_W * GFX_H);
    draw_body();
    ui_show(0);
    ui_present();
    ui_fade_in(10);
    ui_input_flush();

    while (!quit) {
        const uint32_t in = ui_input(NULL);
        if (!in) {
            if (ui_hints_stale()) show();
            ui_hal_wait_vblank();
            continue;
        }
        if (in & UI_BTN_MENU) break;
        switch (focus) {
        case F_CATS:
            if (in & UI_BTN_UP) cat = (cat + nroot - 1) % nroot, item = 0;
            if (in & UI_BTN_DOWN) cat = (cat + 1) % nroot, item = 0;
            build_items();
            if (in & (UI_BTN_A | UI_BTN_RIGHT)) {
                if (root[cat].kind == K_SUB) { if (nitems) focus = F_ITEMS, item = 0; }
                else if (in & UI_BTN_A) activate(&root[cat]);
            }
            if (in & UI_BTN_B) quit = true;
            break;
        case F_ITEMS: {
            const ui_node_t *n = items[item];
            if (in & UI_BTN_UP) item = (item + nitems - 1) % nitems;
            if (in & UI_BTN_DOWN) item = (item + 1) % nitems;
            if (in & UI_BTN_LEFT) step(n, -1);
            if (in & UI_BTN_RIGHT) {
                if (n->kind == K_DYNAMIC || n->kind == K_ACTION) activate(n);
                else step(n, +1);
            }
            if (in & UI_BTN_A) activate(n);
            if (in & UI_BTN_B) focus = F_CATS;
            build_items();   /* a change may show or hide items (the model's) */
            break;
        }
        case F_LIST:
            if (in & UI_BTN_UP) list_sel = list_sel > 0 ? list_sel - 1 : dyn->n - 1;
            if (in & UI_BTN_DOWN) list_sel = list_sel + 1 < dyn->n ? list_sel + 1 : 0;
            if (in & UI_BTN_L) list_sel = list_sel > LIST_ROWS ? list_sel - LIST_ROWS : 0;
            if (in & UI_BTN_R) list_sel = list_sel + LIST_ROWS < dyn->n ? list_sel + LIST_ROWS : dyn->n - 1;
            if (list_sel < 0) list_sel = 0;
            if (list_sel < list_top) list_top = list_sel;
            if (list_sel >= list_top + LIST_ROWS) list_top = list_sel - LIST_ROWS + 1;
            if ((in & UI_BTN_A) && dyn->n && !dyn->dim[list_sel]) {
                focus = F_ITEMS;   /* back to the item, showing its new value */
                show();
                reopen_req = false;
                if (list_node->rowkey) list_node->rowkey(dyn->tag[list_sel], 0);
                if (reopen_req) { reopen_req = false; open_list(list_node); }   /* into a folder */
            }
            if (in & UI_BTN_B) focus = F_ITEMS;
            build_items();
            break;
        }
        /* an action may have drawn a requester over the screen: all of it again */
        gfx_target(ui_back);
        memcpy(ui_back, ui_bg, GFX_W * GFX_H);
        show();
    }
    ui_fade_out(8);
}
