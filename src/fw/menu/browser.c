/*
 * frank-amiga — the file browser (F11) in frank-nes's look: the folder on
 * the left, the chosen file on the right (a picture of what it is, its name,
 * its size, what Enter does with it). What a file is and what Enter does are
 * the build's (ui_host.h: host.cpp): a disk goes into a drive or boots, a
 * Kickstart or a hard disk restarts the Amiga with it, a snapshot loads.
 *
 *   header    0..51     the logo
 *   list      16..271   the folder, its path above it
 *   detail    296..615  the file
 *   footer    428..479  the buttons, the status line
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ui_browser.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ff.h"

#include "menu.h"
#include "ui_host.h"

#include "page.h"

#define LIST_X 24
#define LIST_W 240
#define LIST_Y 92
#define ROW_H 26
#define ROWS 12
#define DET_X 296
#define DET_W (640 - 24 - DET_X)
#define LIST_RECT LIST_X - 8, PG_HEADER_H + 4, LIST_W + 24, PG_FOOTER_Y - PG_HEADER_H - 8
#define DET_RECT DET_X - 16, PG_HEADER_H + 4, 640 - DET_X + 16, PG_FOOTER_Y - PG_HEADER_H - 8

#define MAX_PATH 256
#define MAX_NAME 104
#define MAX_ENTRIES 256

typedef struct {
    char name[MAX_NAME];
    uint32_t size;
    uint8_t kind;               /* FILE_*; FILE_DIR with name ".." : up */
} entry_t;

#define entries ((entry_t *)ui_host_psram_entries(MAX_ENTRIES * sizeof(entry_t)))

static int count, sel, top;
static char cwd[MAX_PATH] = UI_HOST_HOME;
static bool loaded;

/* ---- the folder ---- */

static bool at_root(void) { return !strcmp(cwd, "/") || !cwd[0]; }

static int entry_cmp(const entry_t *a, const entry_t *b) {
    if ((a->kind == FILE_DIR) != (b->kind == FILE_DIR)) return a->kind == FILE_DIR ? -1 : 1;
    return strcasecmp(a->name, b->name);
}

static void list_dir(void) {
    count = 0;
    if (!ui_host_mount()) return;
    FFDIR d;
    FILINFO fi;
    if (f_opendir(&d, cwd) != FR_OK && (!ui_host_remount() || f_opendir(&d, cwd) != FR_OK)) {
        snprintf(cwd, sizeof cwd, "/");
        if (f_opendir(&d, cwd) != FR_OK) return;
    }
    if (!at_root()) {
        snprintf(entries[0].name, MAX_NAME, "..");
        entries[0].kind = FILE_DIR;
        entries[0].size = 0;
        count = 1;
    }
    const int first = count;
    while (count < MAX_ENTRIES && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_HID || fi.fname[0] == '.') continue;
        entry_t *e = &entries[count++];
        snprintf(e->name, MAX_NAME, "%s", fi.fname);
        e->size = (uint32_t)fi.fsize;
        e->kind = (uint8_t)(fi.fattrib & AM_DIR ? FILE_DIR : ui_host_kind(fi.fname, (uint32_t)fi.fsize));
    }
    f_closedir(&d);
    for (int i = first + 1; i < count; i++) {   /* folders first, each by name */
        entry_t t = entries[i];
        int j = i;
        for (; j > first && entry_cmp(&entries[j - 1], &t) > 0; j--) entries[j] = entries[j - 1];
        entries[j] = t;
    }
}

void ui_browser_rescan(void) {
    list_dir();
    sel = top = 0;
}

static void enter_dir(const char *name) {
    const size_t l = strlen(cwd);
    snprintf(cwd + l, sizeof cwd - l, "%s%s", l && cwd[l - 1] == '/' ? "" : "/", name);
    ui_browser_rescan();
}

static void leave_dir(void) {
    if (at_root()) return;
    char from[MAX_NAME];
    char *slash = strrchr(cwd, '/');
    snprintf(from, sizeof from, "%s", slash ? slash + 1 : cwd);
    if (slash == cwd) cwd[1] = 0;
    else if (slash) *slash = 0;
    ui_browser_rescan();
    for (int i = 0; i < count; i++)
        if (!strcmp(entries[i].name, from)) sel = i;
}

static void clamp(void) {
    if (sel >= count) sel = count ? count - 1 : 0;
    if (sel < 0) sel = 0;
    if (sel < top) top = sel;
    if (sel >= top + ROWS) top = sel - ROWS + 1;
    if (top > count - ROWS) top = count - ROWS;
    if (top < 0) top = 0;
}

/* ---- pictures: one character a pixel, '.' clear ---- */

typedef struct { int w, h; const char *const *rows; } icon_t;

static const char *const folder_rows[] = {
    "DDDDD.........", "DGGGGD........", "DDDDDDDDDDDDDD", "DGGGGGGGGGGGGD", "DGGGGGGGGGGGGD",
    "DGGGGGGGGGGGGD", "DGGGGGGGGGGGGD", "DGGGGGGGGGGGGD", "DDDDDDDDDDDDDD",
};
/* a 3.5" disk: the shutter at the top, the label below */
static const char *const disk_rows[] = {
    "KKKKKKKKKKK.", "KKKMMMMMKKKK", "KKKMMKMMKKKK", "KKKMMMMMKKKK", "KKKKKKKKKKKK",
    "KWWWWWWWWWWK", "KWBBBBBBBBWK", "KWWWWWWWWWWK", "KWBBBBBWWWWK", "KKKKKKKKKKKK",
};
static const char *const chip_rows[] = {
    ".M.M.M.M.M..", "KKKKKKKKKKK.", "KKKKKKKKKKK.", "KMKKKKKKKKK.", "KKKKKKKKKKK.",
    "KKKKKKKKKKK.", ".M.M.M.M.M..",
};
static const char *const hdd_rows[] = {
    "MMMMMMMMMMMM", "MWWWWWWWWWWM", "MWKKKKKKKKWM", "MWKKKKKKKKWM", "MWWWWWWWWWWM",
    "MMMMMMMMMMMM", "MKKKKKKKKRRM", "MMMMMMMMMMMM",
};
static const char *const cd_rows[] = {
    "...MMMMMM...", ".MMWWWWWWMM.", "MWWWWMMWWWWM", "MWWWMKKMWWWM", "MWWWMKKMWWWM",
    "MWWWWMMWWWWM", ".MMWWWWWWMM.", "...MMMMMM...",
};
static const char *const snap_rows[] = {
    "...MMMM.....", "MMMMMMMMMMMM", "MKKKKKKKKKKM", "MKKKWWWKKKRM", "MKKWKKKWKKKM",
    "MKKWKKKWKKKM", "MKKKWWWKKKKM", "MMMMMMMMMMMM",
};
static const char *const box_rows[] = {
    "GGGGGGGGGGGG", "GDDDDDDDDDDG", "GGGGGGGGGGGG", "G....DD....G", "G....DD....G",
    "G..........G", "GGGGGGGGGGGG",
};
static const char *const up_rows[] = {
    "...##...", "..####..", ".######.", "##.##.##", "...##...", "...##...", "...#####", "...#####",
};
static const char *const file_rows[] = {
    "MMMMMM..", "M....MM.", "M....MMM", "M......M", "M......M", "M......M", "M......M", "MMMMMMMM",
};
static const icon_t ic_folder = {14, 9, folder_rows}, ic_disk = {12, 10, disk_rows}, ic_chip = {12, 7, chip_rows},
                    ic_hdd = {12, 8, hdd_rows}, ic_cd = {12, 8, cd_rows}, ic_snap = {12, 8, snap_rows},
                    ic_box = {12, 7, box_rows}, ic_up = {8, 8, up_rows}, ic_file = {8, 8, file_rows};

static uint8_t icon_colour(char c) {
    switch (c) {
    case 'W': return C_GREY;
    case 'M': case '#': return C_GREY_MID;
    case 'K': return C_GREY_DARK;
    case 'R': return C_RED;
    case 'B': return C_SEL;
    case 'G': return C_GOLD;
    case 'D': return C_GOLD_DARK;
    }
    return 0;
}

static void draw_icon(const icon_t *ic, int x, int y, int scale) {
    for (int j = 0; j < ic->h; j++)
        for (int i = 0; i < ic->w; i++) {
            const char c = ic->rows[j][i];
            if (c != '.') gfx_fill(x + i * scale, y + j * scale, scale, scale, icon_colour(c));
        }
}

static const icon_t *icon_of(const entry_t *e) {
    if (!strcmp(e->name, "..")) return &ic_up;
    switch (e->kind) {
    case FILE_DIR: return &ic_folder;
    case FILE_DISK: case FILE_SET: return &ic_disk;
    case FILE_KICK: return &ic_chip;
    case FILE_HDF: return &ic_hdd;
    case FILE_CD: return &ic_cd;
    case FILE_STATE: return &ic_snap;
    case FILE_ARCHIVE: return &ic_box;
    }
    return &ic_file;
}

/* ---- drawing ---- */

static void size_text(char *buf, size_t n, uint32_t size) {
    if (size >= 1024 * 1024)
        snprintf(buf, n, "%lu.%lu MB", (unsigned long)(size >> 20), (unsigned long)((size >> 10) % 1024 * 10 / 1024));
    else snprintf(buf, n, "%lu KB", (unsigned long)((size + 1023) >> 10));
}

static void draw_row(int i, int y, bool chosen) {
    const entry_t *e = &entries[i];
    uint8_t ramp = RAMP_TEXT, dim = RAMP_MUTED;
    if (chosen) {
        gfx_round_rect(LIST_X - 8, y, LIST_W + 16, ROW_H - 2, 7, RAMP_SEL);
        ramp = dim = RAMP_ONSEL;
    } else if (e->kind == FILE_OTHER) {
        ramp = RAMP_MUTED;
    }
    const icon_t *ic = icon_of(e);
    draw_icon(ic, LIST_X + (14 - ic->w) / 2, y + (ROW_H - 2 - ic->h) / 2, 1);
    int name_w = LIST_W - 22;
    if (e->kind != FILE_DIR) {
        char s[16];
        size_text(s, sizeof s, e->size);
        const int sw = text_width(&font_small, s, -1);
        text_level_max(chosen ? 12 : 15);
        text_draw(&font_small, LIST_X + LIST_W - sw, y + 16, s, dim);
        text_level_max(15);
        name_w -= sw + 10;
    }
    text_draw_fit(e->kind == FILE_DIR ? &font_bold : &font_body, LIST_X + 22, y + 17, name_w, e->name, ramp);
}

static void draw_list(void) {
    /* the path, as a breadcrumb, and how many */
    char path[MAX_PATH + 8], n[16];
    snprintf(path, sizeof path, "SD%s", at_root() ? "" : cwd);
    for (char *p = path; *p; p++)
        if (*p == '/') {   /* " / " between the folders */
            memmove(p + 3, p + 1, strlen(p + 1) + 1);
            p[0] = ' ', p[1] = '/', p[2] = ' ';
            p += 2;
        }
    snprintf(n, sizeof n, "%d", count - (at_root() ? 0 : 1));
    const int cw = text_width(&font_small, n, -1);
    text_draw(&font_small, LIST_X + LIST_W - cw, 80, n, RAMP_MUTED);
    text_draw_fit(&font_small, LIST_X, 80, LIST_W - cw - 16, path, RAMP_ACCENT);
    for (int r = 0; r < ROWS && top + r < count; r++) draw_row(top + r, LIST_Y + r * ROW_H, top + r == sel);
    const int tx = LIST_X + LIST_W + 12;
    if (count <= ROWS) {
        gfx_fill(tx, PG_HEADER_H + 16, 1, PG_FOOTER_Y - PG_HEADER_H - 32, C_DIVIDER);
    } else {
        const int ty = LIST_Y, th = ROWS * ROW_H - 2;
        gfx_fill(tx, ty, 2, th, C_DIVIDER);
        int h = th * ROWS / count;
        if (h < 16) h = 16;
        gfx_fill(tx, ty + (th - h) * top / (count - ROWS), 2, h, C_GREY_MID);
    }
    if (!count) text_draw(&font_body, LIST_X, LIST_Y + 17, ui_host_mount() ? "This folder is empty" : "No card", RAMP_MUTED);
}

static const char *what_enter_does(int kind) {
    switch (kind) {
    case FILE_DISK: return "Into a drive, or boots it: the drives emptied, it in DF0, a cold start.";
    case FILE_SET: return "Boots its first disk; the others are there to swap (F12, Drives).";
    case FILE_KICK: return "The Amiga's Kickstart: a cold start with it, kept in the settings.";
    case FILE_HDF: return "The hard disk (IDE): on an A600 or A1200, the machine becomes one if need be.";
    case FILE_STATE: return "The machine as it was saved: memory, the disks, where it was.";
    case FILE_CD: return "The CD32's disc: the machine becomes a CD32.";
    case FILE_ARCHIVE: return "Built into a hard disk once and booted WHDLoad's way, on the A1200.";
    }
    return "Not a file the Amiga takes.";
}

static void draw_detail(void) {
    if (!count) return;
    const entry_t *e = &entries[sel];
    if (e->kind == FILE_DIR) return;   /* a folder says all it has in the list */
    const icon_t *ic = icon_of(e);
    const int scale = 9, iw = ic->w * scale, ih = ic->h * scale;
    const int ix = DET_X + (DET_W - iw) / 2, iy = 74 + (100 - ih) / 2;
    gfx_shadow(ix, iy + 8, iw, ih, 6, 14, 9, RAMP_SHADOW);
    draw_icon(ic, ix, iy, scale);
    int y = 214;
    char kind[48];
    snprintf(kind, sizeof kind, "%s", ui_host_kind_label(e->kind));
    for (char *p = kind; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    text_draw(&font_small, DET_X, y, kind, RAMP_ACCENT);
    y += 30;
    /* the name without its extension, as a title */
    char title[MAX_NAME];
    snprintf(title, sizeof title, "%s", e->name);
    char *dot = strrchr(title, '.');
    if (dot && dot != title) *dot = 0;
    const int lines = text_draw_wrap(&font_head, DET_X, y, DET_W, 28, 3, title, RAMP_TEXT, true);
    y += (lines - 1) * 28 + 26;
    char s[16];
    size_text(s, sizeof s, e->size);
    text_draw(&font_bold, DET_X, y, s, RAMP_MUTED);
    y += 30;
    text_level_max(12);
    text_draw_wrap(&font_body, DET_X, y, DET_W, 20, 4, what_enter_does(e->kind), RAMP_TEXT, true);
    text_level_max(15);
}

static void draw_footer(void) {
    ui_back_restore(PG_FOOTER_RECT);
    int x = PG_MARGIN;
    const entry_t *e = count ? &entries[sel] : NULL;
    if (e && e->kind != FILE_OTHER) x = ui_hint(x, PG_HINT_Y, UI_BTN_A, e->kind == FILE_DIR ? "Open" : "Use");
    x = ui_hint(x, PG_HINT_Y, UI_BTN_B, at_root() ? "Close" : "Back");
    (void)x;
    if (pg_status()[0]) pg_draw_status();
    else if (count) {
        char pos[24];
        snprintf(pos, sizeof pos, "%d / %d", sel + 1, count);
        text_level_max(9);
        text_draw(&font_small, GFX_W - PG_MARGIN - text_width(&font_small, pos, -1), PG_HINT_Y + 18, pos, RAMP_CHROME);
        text_level_max(15);
    }
}

static void draw_all(void) {
    gfx_target(ui_back);
    ui_back_restore(PG_BODY_RECT);
    draw_list();
    draw_detail();
    draw_footer();
}

static void show(void) {
    draw_all();
    ui_hal_wait_vblank();
    ui_copy_rect(PG_BODY_RECT);
    ui_copy_rect(PG_FOOTER_RECT);
}

/* what an action says before it works (ui_host_activate) */
static void say(const char *what) {
    pg_set_status(what);
    gfx_target(ui_back);
    draw_footer();
    ui_copy_rect(PG_FOOTER_RECT);
}

/* Enter on a file: true when the Amiga got it */
static bool use(const entry_t *e) {
    char path[MAX_PATH + MAX_NAME + 2];
    snprintf(path, sizeof path, "%s%s%s", cwd, at_root() ? "" : "/", e->name);
    const int r = ui_host_activate(path, e->kind, say);
    if (r < 0) { pg_set_status(""); return false; }   /* cancelled */
    char s[80];
    snprintf(s, sizeof s, "%.60s: %s", e->name, r > 0 ? "done" : "FAILED");
    pg_set_status(s);
    return r > 0;
}

bool ui_browser_run(void) {
    loaded = false;
    pg_set_status(ui_host_mount() ? "" : "No card");
    if (!count || menu_rescan_wanted) { menu_rescan_wanted = false; ui_browser_rescan(); }
    clamp();

    theme_load_palette();
    gfx_target(ui_bg);
    pg_draw_page();
    memcpy(ui_back, ui_bg, GFX_W * GFX_H);
    draw_all();
    ui_show(0);
    ui_present();
    ui_fade_in(10);
    ui_input_flush();

    for (;;) {
        const uint32_t in = ui_input(NULL);
        if (!in) {
            const int ch = ui_hal_char();   /* a letter: the first name with it */
            if (ch > ' ') {
                for (int k = 1; k <= count; k++) {
                    const int i = (sel + k) % count;
                    const char c = entries[i].name[0];
                    if ((c | 32) == (ch | 32)) { sel = i; break; }
                }
                clamp();
                show();
            } else if (ui_hints_stale()) {
                show();
            }
            ui_hal_wait_vblank();
            continue;
        }
        if (in & UI_BTN_MENU) break;
        if (in & UI_BTN_UP) sel = sel > 0 ? sel - 1 : count - 1;
        if (in & UI_BTN_DOWN) sel = sel + 1 < count ? sel + 1 : 0;
        if (in & (UI_BTN_L | UI_BTN_LEFT)) sel -= ROWS;
        if (in & (UI_BTN_R | UI_BTN_RIGHT)) sel += ROWS;
        clamp();
        if (in & UI_BTN_B) {
            if (at_root() || !strcmp(cwd, UI_HOST_HOME)) break;
            leave_dir();
        }
        if ((in & UI_BTN_A) && count) {
            const entry_t e = entries[sel];
            if (e.kind == FILE_DIR) {
                if (!strcmp(e.name, "..")) leave_dir();
                else enter_dir(e.name);
                pg_set_status("");
            } else if (e.kind != FILE_OTHER) {
                if (use(&e)) { loaded = true; break; }
                if (menu_rescan_wanted) { menu_rescan_wanted = false; ui_browser_rescan(); }
            }
            clamp();
            memcpy(ui_back, ui_bg, GFX_W * GFX_H);   /* a requester may be over it */
        }
        show();
    }
    ui_fade_out(8);
    return loaded;
}
