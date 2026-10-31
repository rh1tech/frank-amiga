/*
 * frank-amiga — master: the file browser (F11), frank-dino's.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * frank-dino's src/ui/ui_browser.c (ported from pico-speccy's file
 * browser): the layout, the info pane, F3's filter and the keys are
 * theirs. What a file is and what Enter does with it are this machine's:
 * a disk image goes into DF0 or DF1 or boots, a Kickstart or a hard-disk
 * image restarts the Amiga with it, a savestate loads. One volume (the
 * card); no archives.
 */

#include "ui_browser.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "ff.h"

#include "media.h"
#include "menu.h"
#include "ui_dialog.h"
#include "ui_gfx.h"
#include "ui_nav.h"
#include "ui_psram.h"
#include "ui_render.h"
#include "vga.h"

/* What a file is (by its name, or a Kickstart by its size). */
typedef enum { FILE_DIR, FILE_DISK, FILE_KICK, FILE_HDF, FILE_STATE, FILE_OTHER } file_kind_t;

#define STORAGE_MAX_PATH 256
#define STORAGE_MAX_NAME 104
typedef struct {
    char     name[STORAGE_MAX_NAME];
    uint32_t size;
    uint8_t  kind;
} storage_entry_t;

static bool ends_with(const char *s, const char *ext) {
    const size_t n = strlen(s), m = strlen(ext);
    return n > m && !strcasecmp(s + n - m, ext);
}

static int entry_cmp(const storage_entry_t *a, const storage_entry_t *b) {
    if ((a->kind == FILE_DIR) != (b->kind == FILE_DIR)) return a->kind == FILE_DIR ? -1 : 1;
    return strcasecmp(a->name, b->name);
}

/* The directory's entries, folders first, each sorted. */
static int storage_list(const char *dir, storage_entry_t *out, int max) {
    if (!media_mount()) return -1;
    char path[STORAGE_MAX_PATH + 4];
    snprintf(path, sizeof path, "0:%s", dir);
    DIR d;
    FILINFO fi;
    if (f_opendir(&d, path) != FR_OK && (!media_remount() || f_opendir(&d, path) != FR_OK))
        return -1;
    int n = 0;
    while (n < max && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_HID || fi.fname[0] == '.') continue;
        storage_entry_t *e = &out[n];
        snprintf(e->name, sizeof e->name, "%s", fi.fname);
        e->size = (uint32_t)fi.fsize;
        if (fi.fattrib & AM_DIR) e->kind = FILE_DIR;
        else if (ends_with(fi.fname, ".adf") || ends_with(fi.fname, ".ipf") ||
                 ends_with(fi.fname, ".scp")) e->kind = FILE_DISK;
        else if (ends_with(fi.fname, ".hdf")) e->kind = FILE_HDF;
        else if (ends_with(fi.fname, ".sav")) e->kind = FILE_STATE;
        else if (fi.fsize == 262144u || fi.fsize == 524288u) e->kind = FILE_KICK;
        else e->kind = FILE_OTHER;
        n++;
    }
    f_closedir(&d);
    for (int i = 1; i < n; i++) {           /* insertion sort: a few hundred at most */
        storage_entry_t t = out[i];
        int j = i;
        for (; j > 0 && entry_cmp(&out[j - 1], &t) > 0; j--) out[j] = out[j - 1];
        out[j] = t;
    }
    return n;
}

/* ── where we are ────────────────────────────────────────────────────── */

/*
 * The listing, over in the PSRAM.
 *
 * Eighteen kilobytes of directory entries in a 512 KB part that is 93 %
 * spoken for, read only with the Z80 stopped and never on the bus
 * engine's path -- which is the whole test for what belongs over there.
 */
#define MAX_ENTRIES 256
#define entries ((storage_entry_t *)UI_PSRAM_ENTRIES)   /* 28 KB */

static int  entry_count;
static int  sel, top;                   /* selection and first visible row */
static char cwd[STORAGE_MAX_PATH] = "/amiga";
static char status[64];
static bool loaded_something;

/* Incremental search: their F3, with the query in the footer. */
static bool searching;
static char query[32];

/* ── layout ──────────────────────────────────────────────────────────── */

/*
 * Theirs, from computeBL(). The one number that differs is the info
 * pane's width, and only because their `cols() >= 52` test lands on the
 * other side of this surface's 53.
 */
static struct {
    int ix, iy, iw, ih;            /* the window's inside */
    int row_h, rows;
    int lx, ly, lw, lh;            /* the listview */
    int body_y;                    /* its first row */
    int f1_y, f2_y, fx, fw;        /* the Drawer / File fields */
    int btn_y;
} L;

static const int win_x = 8, win_y = UI_FONT_H + 4;
static const int win_w = UI_SURF_W - 16;
static const int win_h = UI_SURF_H - (UI_FONT_H + 4) - 4;

static void compute_layout(void) {
    const int th = UI_FONT_H + 1;
    L.ix = win_x + 6;
    L.iy = win_y + th + 2;
    L.iw = win_w - 12;
    L.ih = win_h - th - 5;
    L.row_h = UI_FONT_H + 1;

    const int fh = UI_FONT_H + 5;           /* a text field, a button */
    L.btn_y = L.iy + L.ih - fh - 4;
    L.f2_y = L.btn_y - fh - 6;
    L.f1_y = L.f2_y - fh - 3;
    L.lx = L.ix + 6;
    L.ly = L.iy + 4;
    L.lw = L.iw - 12;
    L.lh = L.f1_y - 6 - L.ly;
    L.body_y = L.ly + 3;
    L.rows = (L.lh - 6) / L.row_h;
    L.fx = L.ix + 6 + 8 * UI_FONT_W;
    L.fw = L.ix + L.iw - 6 - L.fx;
}

/* ── the filter ──────────────────────────────────────────────────────── */

/*
 * Directories always pass; files pass on a case-insensitive substring
 * match. Same semantics as their nameMatches(), over this array instead
 * of their index -- so `vis_to_idx` is the equivalent of their visToIdx
 * and every cursor number below is in the visible domain.
 */
static bool name_matches(const storage_entry_t *e) {
    if (!query[0] || e->kind == FILE_DIR) return true;
    const size_t qn = strlen(query);
    for (const char *p = e->name; *p; p++) {
        size_t i = 0;
        while (i < qn && p[i] && toupper((uint8_t)p[i]) == toupper((uint8_t)query[i])) i++;
        if (i == qn) return true;
    }
    return false;
}

static int vis_total(void) {
    if (!query[0]) return entry_count;
    int n = 0;
    for (int i = 0; i < entry_count; i++) if (name_matches(&entries[i])) n++;
    return n;
}

static int vis_to_idx(const int v) {
    if (!query[0]) return (v >= 0 && v < entry_count) ? v : -1;
    int n = 0;
    for (int i = 0; i < entry_count; i++)
        if (name_matches(&entries[i]) && n++ == v) return i;
    return -1;
}

static const storage_entry_t *vis_entry(const int v) {
    const int i = vis_to_idx(v);
    return i < 0 ? NULL : &entries[i];
}

/* ── what a file is ──────────────────────────────────────────────────── */

static const char *type_label(const storage_entry_t *e) {
    switch (e->kind) {
        case FILE_DIR:   return "Folder";
        case FILE_DISK:  return "Floppy disk";
        case FILE_KICK:  return "Kickstart ROM";
        case FILE_HDF:   return "Hard disk image";
        case FILE_STATE: return "Savestate";
        default:         return "File";
    }
}

static bool runnable(const storage_entry_t *e) {
    return e->kind != FILE_OTHER;
}

/* ── drawing: an ASL file requester ──────────────────────────────────── */

static void draw_chrome(void) {
    ui_fill(0, 0, UI_SURF_W, UI_SURF_H, C_BG);
    char t[80];
    snprintf(t, sizeof t, "frank-amiga  %s", ui_machine_line());
    ui_screen_bar(t);
}

static void draw_header(void) {
    char title[48];
    const int n = vis_total();
    if (n > 0) snprintf(title, sizeof title, "Select a file   %d/%d", sel + 1, n);
    else       snprintf(title, sizeof title, "Select a file");
    ui_window(win_x, win_y, win_w, win_h, title, true, NULL, NULL, NULL, NULL);
}

static void size_text(const storage_entry_t *e, char *buf, size_t n) {
    if (e->kind == FILE_DIR)        snprintf(buf, n, "Drawer");
    else if (e->size < 100000u)     snprintf(buf, n, "%u", (unsigned)e->size);
    else if (e->size < 10u << 20)   snprintf(buf, n, "%uK", (unsigned)(e->size >> 10));
    else                            snprintf(buf, n, "%uM", (unsigned)(e->size >> 20));
}

static void draw_list_row(const int vis_row) {
    if (vis_row < 0 || vis_row >= L.rows) return;
    const int y = L.body_y + vis_row * L.row_h;
    const int v = top + vis_row;
    const int n = vis_total();
    const bool is_sel = (v == sel) && (v < n);
    const int sb = (n > L.rows) ? 18 : 0;   /* the scroller */
    const int x = L.lx + 3, w = L.lw - 6 - sb;
    ui_fill(x, y, w, L.row_h, is_sel ? C_SEL_BG : C_PANEL);
    if (v >= n) return;

    const storage_entry_t *e = vis_entry(v);
    if (!e) return;
    /* drawers in white, as ASL shows them; files black, others ghosted */
    const ui_color_t ink = e->kind == FILE_DIR ? C_WHITE : runnable(e) ? C_TEXT : C_TEXT_DIM;
    char sz[16];
    size_text(e, sz, sizeof sz);
    const int szw = 7 * UI_FONT_W;
    ui_text_clip_mid(x + 4, y + 1, w - szw - 16, e->name, ink);
    ui_text(x + w - 4 - ui_text_width(sz), y + 1, sz, ink);
}

static void draw_scrollbar(void) {
    const int n = vis_total();
    if (n <= L.rows) return;
    /* a proportional gadget: a recessed track, a raised knob */
    const int x = L.lx + L.lw - 3 - 16, y = L.ly + 3, h = L.lh - 6;
    ui_fill(x, y, 16, h, C_PANEL_ALT);
    ui_bevel(x, y, 16, h, false);
    int th = (h - 4) * L.rows / n;
    if (th < 8) th = 8;
    const int span = h - 4 - th;
    const int max_top = n - L.rows;
    const int ty = y + 2 + (max_top > 0 ? span * top / max_top : 0);
    ui_fill(x + 2, ty, 12, th, C_PANEL);
    ui_bevel(x + 2, ty, 12, th, true);
}

static void draw_list(void) {
    ui_fill(L.lx, L.ly, L.lw, L.lh, C_PANEL);
    ui_bevel(L.lx, L.ly, L.lw, L.lh, false);
    for (int r = 0; r < L.rows; r++) draw_list_row(r);
    draw_scrollbar();
}

/* A labelled, recessed text field (ASL's Drawer / File gadgets). */
static void field(const int y, const char *label, const char *text, const char *right,
                  const ui_color_t right_ink) {
    const int fh = UI_FONT_H + 5;
    ui_text(L.fx - ui_text_width(label) - 8, y + 3, label, C_TEXT);
    ui_fill(L.fx, y, L.fw, fh, C_PANEL);
    ui_bevel(L.fx, y, L.fw, fh, false);
    const int rw = right && *right ? ui_text_width(right) : 0;
    if (rw) ui_text(L.fx + L.fw - 8 - rw, y + 3, right, right_ink);
    ui_text_clip_mid(L.fx + 8, y + 3, L.fw - 24 - rw, text, C_TEXT);
}

static void draw_info(void) {
    if (searching) {
        char q[sizeof query + 2];
        snprintf(q, sizeof q, "%s_", query);
        field(L.f1_y, "Pattern", q, "Esc: off", C_TEXT_DIM);
    } else {
        field(L.f1_y, "Drawer", cwd, NULL, C_TEXT);
    }
    const storage_entry_t *e = vis_entry(sel);
    if (status[0])
        field(L.f2_y, "File", e ? e->name : "", status, C_WHITE);
    else
        field(L.f2_y, "File", e ? e->name : (query[0] ? "(no match)" : "(empty)"),
              e ? type_label(e) : "", e && runnable(e) ? C_TEXT : C_TEXT_DIM);
}

/* ASL's buttons, each with its key (no mouse here). */
static void draw_footer(void) {
    static const char *const b[4] = {
        "Use " SYM_ENTER, SYM_LEFT " Parent", "F12 Settings", "Esc Cancel",
    };
    const int fh = UI_FONT_H + 5;
    const int x0 = L.ix + 6, x1 = L.ix + L.iw - 6;
    int w[4], total = 0;
    for (int i = 0; i < 4; i++) { w[i] = ui_text_width(b[i]) + 24; total += w[i]; }
    const int gap = (x1 - x0 - total) / 3;
    int x = x0;
    for (int i = 0; i < 4; i++) {
        ui_button(x, L.btn_y, w[i], fh, b[i], false);
        x += w[i] + gap;
    }
}

static void frame_fix(void) { }

static void draw_all(void) {
    draw_chrome();
    draw_header();
    draw_list();
    draw_info();
    draw_footer();
    frame_fix();
}

/* ── navigation ──────────────────────────────────────────────────────── */

static void clamp_view(void) {
    const int n = vis_total();
    if (sel >= n) sel = n ? n - 1 : 0;
    if (sel < 0) sel = 0;
    if (sel < top) top = sel;
    if (sel >= top + L.rows) top = sel - L.rows + 1;
    if (top > n - L.rows) top = n - L.rows;
    if (top < 0) top = 0;
}

static bool at_volume_root(void) { return !strcmp(cwd, "/"); }

void ui_browser_rescan(void) {
    entry_count = storage_list(cwd, entries, MAX_ENTRIES);
    if (entry_count < 0) entry_count = 0;
    sel = 0;
    top = 0;
}

static void move_sel(const int delta) {
    const int n = vis_total();
    if (n <= 0) return;
    sel += delta;
    clamp_view();
}

static void jump_to(const char c) {
    const int n = vis_total();
    if (n <= 0) return;
    const char want = (char)toupper((uint8_t)c);
    for (int k = 1; k <= n; k++) {
        const int v = (sel + k) % n;
        const storage_entry_t *e = vis_entry(v);
        if (e && toupper((uint8_t)e->name[0]) == want) { sel = v; clamp_view(); return; }
    }
}

static void enter_dir(const char *name) {
    const size_t len = strlen(cwd);
    if (len + strlen(name) + 2 >= sizeof cwd) return;
    if (cwd[len - 1] != '/') strcat(cwd, "/");
    strcat(cwd, name);
    query[0] = 0;
    ui_browser_rescan();
}

static void leave_dir(void) {
    if (at_volume_root()) return;
    char *slash = strrchr(cwd, '/');
    if (!slash) return;
    /* the folder we came from stays selected */
    char from[STORAGE_MAX_NAME];
    snprintf(from, sizeof from, "%s", slash + 1);
    if (slash == cwd) cwd[1] = 0;
    else              *slash = 0;
    query[0] = 0;
    ui_browser_rescan();
    for (int i = 0; i < entry_count; i++)
        if (!strcmp(entries[i].name, from)) { sel = i; break; }
}

static void show(const char *what) {
    snprintf(status, sizeof status, "%s", what);
    draw_info();
    vga_ui_present();      /* before the work it announces */
}

/* Enter on a file: what it is decides. True when the Amiga got it (the
 * browser closes then). */
static bool activate(void) {
    const storage_entry_t *e = vis_entry(sel);
    if (!e) return false;
    if (e->kind == FILE_DIR) { enter_dir(e->name); return false; }
    if (!runnable(e)) { snprintf(status, sizeof status, "Nothing here opens that."); return false; }

    char path[STORAGE_MAX_PATH + STORAGE_MAX_NAME + 2];
    snprintf(path, sizeof path, "%s%s%s", cwd,
             cwd[strlen(cwd) - 1] == '/' ? "" : "/", e->name);
    bool ok = false;
    switch (e->kind) {
    case FILE_DISK: {
        static const char *const btns[3] = { "DF0", "DF1", "Boot" };
        const int c = ui_choice("Put the disk into", btns, 3, 0, -1);
        draw_all();
        if (c < 0) return false;
        show(c == 2 ? "Booting..." : "Inserting...");
        if (c < 2) {
            ok = media_insert(c, path);
        } else {
            snprintf(media_config.df0, sizeof media_config.df0, "0:%s", path);
            ok = media_boot();
        }
        break;
    }
    case FILE_KICK:
        if (!ui_confirm("Restart the Amiga with\nthis Kickstart?", "Kickstart", true)) {
            draw_all();
            return false;
        }
        draw_all();
        show("Restarting...");
        ui_set_kick(path);
        ok = media_boot();
        break;
    case FILE_HDF:
        if (!ui_confirm("Make it the hard disk?\nThe Amiga cold-starts.", "Hard disk", true)) {
            draw_all();
            return false;
        }
        draw_all();
        show("Restarting...");
        ok = media_set_hdf(path);
        break;
    case FILE_STATE:
        if (!ui_confirm("Load this savestate?\nThe machine as it is now is lost.", "Savestate", true)) {
            draw_all();
            return false;
        }
        draw_all();
        show("Loading...");
        ok = media_state_file(true, path);
        break;
    default:
        break;
    }
    snprintf(status, sizeof status, "%s: %s", e->name, ok ? "done" : "FAILED");
    return ok;
}

/* ── keys ────────────────────────────────────────────────────────────── */

typedef enum {
    BK_NONE = 0, BK_UP, BK_DOWN, BK_LEFT, BK_RIGHT, BK_ENTER, BK_ESC,
    BK_PGUP, BK_PGDN, BK_HOME, BK_END, BK_BACK, BK_CLOSE, BK_SETTINGS,
    BK_FIND, BK_CHAR
} bkey_t;

/*
 * The continuation of an escape sequence is read with a timeout, for the
 * same reason the settings menu reads it that way: Escape is a key here
 * too, and waiting for ever to find out whether a '[' is coming would
 * hang on every press of it.
 */
#define ESC_CONT_MS 20

static bkey_t next_key(char *ch) {
    for (;;) {
        const int c = menu_wait_key();
        if (c < 0) continue;

        if (c == 0x1B) {
            const int b = menu_wait_key_timeout(ESC_CONT_MS);
            if (b != '[' && b != 'O') return BK_ESC;
            switch (menu_wait_key_timeout(ESC_CONT_MS)) {
                case 'A': return BK_UP;
                case 'B': return BK_DOWN;
                case 'C': return BK_RIGHT;
                case 'D': return BK_LEFT;
                case 'H': return BK_HOME;
                case 'F': return BK_END;
                case '5': menu_wait_key_timeout(ESC_CONT_MS); return BK_PGUP;
                case '6': menu_wait_key_timeout(ESC_CONT_MS); return BK_PGDN;
                default:  continue;
            }
        }

        switch (c) {
            case '\r':
            case '\n': return BK_ENTER;
            case 0x7F:
            case '\b': return BK_BACK;
            case '\t': return BK_CLOSE;         /* F11 / Tab */
            case '\\': return BK_SETTINGS;      /* F12 */
            case 0x06: return BK_FIND;          /* F3, as usbkbd sends it */
            default:
                if (c >= ' ' && c < 0x7F) { *ch = (char)c; return BK_CHAR; }
                continue;
        }
    }
}

/* ── the session ─────────────────────────────────────────────────────── */

bool ui_browser_run(void) {
    compute_layout();
    loaded_something = false;
    searching = false;
    query[0] = 0;
    snprintf(status, sizeof status, "%s", media_mount() ? "" : "No card mounted.");

    if (!entry_count) ui_browser_rescan();
    clamp_view();
    draw_all();

    for (;;) {
        char ch = 0;
        const bkey_t k = next_key(&ch);

        /*
         * Find mode owns the printable keys while it is up: a letter
         * extends the query rather than jumping, which is the one thing
         * the two gestures cannot both have.
         */
        if (searching) {
            switch (k) {
                case BK_CHAR: {
                    const size_t n = strlen(query);
                    if (n + 1 < sizeof query) { query[n] = ch; query[n + 1] = 0; }
                    sel = top = 0;
                    break;
                }
                case BK_BACK: {
                    const size_t n = strlen(query);
                    if (n) query[n - 1] = 0;
                    else   searching = false;
                    sel = top = 0;
                    break;
                }
                case BK_ESC:
                    searching = false;
                    query[0] = 0;
                    sel = top = 0;
                    break;
                case BK_ENTER:
                    searching = false;      /* keep the filter, leave the prompt */
                    break;
                case BK_UP:   move_sel(-1); break;
                case BK_DOWN: move_sel(+1); break;
                default: break;
            }
            clamp_view();
            draw_all();
            continue;
        }

        switch (k) {
            case BK_UP:   move_sel(-1); break;
            case BK_DOWN: move_sel(+1); break;
            case BK_PGUP: move_sel(-L.rows); break;
            case BK_PGDN: move_sel(+L.rows); break;
            case BK_HOME: move_sel(-MAX_ENTRIES); break;
            case BK_END:  move_sel(+MAX_ENTRIES); break;
            case BK_RIGHT:
            case BK_ENTER:
                status[0] = 0;
                if (activate()) {
                    draw_all();
                    return true;            /* the Amiga has it: back to it */
                }
                break;
            case BK_LEFT:
            case BK_BACK:  status[0] = 0; leave_dir(); break;
            case BK_FIND:  searching = true; query[0] = 0; sel = top = 0; break;

            case BK_SETTINGS:
                ui_menu_run();
                if (menu_rescan_wanted) { menu_rescan_wanted = false; ui_browser_rescan(); }
                break;

            case BK_ESC:
            case BK_CLOSE:
                return loaded_something;

            case BK_CHAR:
                if (ch != ' ') jump_to(ch);
                break;

            default: break;
        }
        clamp_view();
        draw_all();
    }
}
