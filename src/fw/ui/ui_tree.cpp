/*
 * frank-amiga (one chip) — the settings menu (F12), as a frank-dino UI tree.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The two-chip master's tree (dual/master/src/ui/ui_tree.c) for this
 * build's machine: the models pico-amiga emulates, its Kickstarts (built in
 * or on the card), four drives, the hard disks, the CD32's disc, snapshots,
 * sound, input and the picture. A node's slot is a byte; settings kept
 * wider (std::string paths, the machine) go through shadow bytes filled
 * when the menu opens, and a node's changed() applies the new value at
 * once - those that need it cold-start the Amiga behind the menu.
 */
#include "ui_model.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <string>

#include "ff.h"
#include "pico/stdlib.h"
#include "frank/platform.h"
#include "frank/psram.h"

#include "app/Config.h"
#include "audio_out.h"
#include "fw_main.h"
#include "input.h"
#include "machine.h"
#include "menu.h"
#include "roms.h"
#include "settings.h"
#include "snapshot.h"
#include "ui_host.h"
#include "ui_render.h"
#include "video.h"
#include "video_modes.h"

extern "C" {

/* ── values (frank-dino) ─────────────────────────────────────────────── */

int32_t ui_node_value(const ui_node_t *n) {
    return n->slot ? (int32_t)*n->slot : 0;
}

void ui_node_set_value(const ui_node_t *n, const int32_t v) {
    if (!n->slot) return;
    if ((int32_t)*n->slot == v) return;
    *n->slot = (uint8_t)v;
    if (n->changed) n->changed();
}

const char *ui_node_value_label(const ui_node_t *n) {
    static char buf[UI_DYN_VALUE_LEN];

    if (n->vlabel) return n->vlabel();

    switch (n->kind) {
        case K_RADIO:
        case K_BOOL: {
            const int32_t v = ui_node_value(n);
            uint8_t cnt;
            const ui_option_t *o = ui_node_options(n, &cnt);
            for (uint8_t i = 0; i < cnt; i++)
                if (o[i].value == v) return o[i].slabel ? o[i].slabel : o[i].label;
            return "";
        }
        case K_INT:
            snprintf(buf, sizeof buf, "%ld", (long)ui_node_value(n));
            return buf;
        default:
            return "";
    }
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    char buf[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    ui_status(buf);
}

static const char *base(const char *path) {
    const char *b = strrchr(path, '/');
    return b ? b + 1 : path;
}

/* ── shadows of the settings that are not a byte ─────────────────────── */

static uint8_t sh_model, sh_bool[8], sh_mouse;
enum { B_CURSOR, B_VCENTRE, B_SKIP, B_LED, B_METER, B_SWAP, B_KEYMOUSE, B_WARPLOAD };

static void sync_shadows(void) {
    sh_model = Config::machine;
    sh_bool[B_CURSOR] = Config::CursorAsJoy;
    sh_bool[B_VCENTRE] = Config::vcentre;
    sh_bool[B_SKIP] = Config::frame_skip;
    sh_bool[B_LED] = Config::disk_led;
    sh_bool[B_METER] = Config::meter;
    sh_bool[B_SWAP] = Config::joy_swap;
    sh_bool[B_KEYMOUSE] = Config::KeyAsMouse;
    sh_bool[B_WARPLOAD] = Config::warp_load;
    sh_mouse = (uint8_t)((Config::mouse_sens + 32) / 64);
    if (sh_mouse < 1) sh_mouse = 1;
    if (sh_mouse > 10) sh_mouse = 10;
}

/* A cold start with the configuration as it now is (behind the menu). */
static void restart(const char *what) {
    say("%s: restarting...", what);
    ui_flush_dirty();
    const bool ok = machine_apply_kickstart();
    settings_save();
    say(ok ? "%s: restarted" : "%s: restart FAILED", what);
}

/* ── Machine ─────────────────────────────────────────────────────────── */

static const ui_option_t opt_model[] = {
    { "Amiga 500 (OCS, 68000, 512K+512K)",  MACHINE_A500,  "A500"  },
    { "Amiga 500+ (ECS, 1 MB chip)",        MACHINE_A500P, "A500+" },
    { "Amiga 600 (ECS, IDE hard disk)",     MACHINE_A600,  "A600"  },
    { "Amiga 1200 (AGA, 68EC020, IDE)",     MACHINE_A1200, "A1200" },
    { "Amiga CD32 (AGA, CD drive)",         MACHINE_CD32,  "CD32"  },
};

static void model_changed(void) {
    Config::machine = sh_model;
    /* the Kickstart that goes with it, when the card has one: an A500 left
     * with the A1200's AROS crashes most demos */
    const char *k = machine_match_kick();
    if (k) printf("Model %s: Kickstart %s\n", machine_name(), k);
    restart(machine_name());
}

static const ui_option_t opt_fast[] = {
    { "None", 0, NULL }, { "1 MB", 1, NULL }, { "2 MB", 2, NULL }, { "4 MB", 4, NULL },
};
static void fast_changed(void) { restart("Fast RAM"); }
static bool is_gayle(void) { return Config::machine == MACHINE_A600 || Config::machine == MACHINE_A1200; }

static const ui_option_t opt_a600chip[] = {
    { "1 MB", 1, NULL }, { "2 MB (A601)", 2, "2 MB" },
};
static bool is_a600(void) { return Config::machine == MACHINE_A600; }
static void a600chip_changed(void) { restart("Chip RAM"); }

static const ui_option_t opt_bus[] = {
    { "Off (CPU as fast as it goes)", 0, "Off" },
    { "Stock A1200",                  1, "Stock" },
    { "With the cache counted",       2, "Cached" },
    { "Stock, cached when music lags", 3, "Auto" },
};
static bool is_aga(void) { return Config::machine == MACHINE_A1200 || Config::machine == MACHINE_CD32; }
static void bus_changed(void) { settings_apply_chip_bus(); }

static void reset_action(void) {
    input_request_reset();
    say("Ctrl-Amiga-Amiga: when the menu closes");
}

static void cold_action(void) { restart("Cold start"); }

/* ── file pickers (Kickstart, disks, hard disk) ──────────────────────── */

#define PICK_MAX   (UI_DYN_MAX_ROWS - 1)
#define PICK_NAME  128
static char pick_names[PICK_MAX][PICK_NAME] FRANK_PSRAM_BSS;
static ui_dynrows_t tmp FRANK_PSRAM_BSS;   /* kick_build's card half */
static int pick_builtin;             /* rows before the files: built-in ROMs */

/* Rows: `none` first where there is one (tag -1), then the files of `dir`
 * (tags index pick_names). */
static void pick_build(ui_dynrows_t *d, const char *dir, const char *none, const char *current) {
    ui_dyn_clear(d);
    if (none) ui_dyn_add(d, none, current[0] ? "" : "now", -1, false);
    if (!current[0]) ui_dyn_focus_tag(d, -1);
    if (!ui_host_mount()) return;
    FFDIR dd;
    FILINFO fi;
    if (f_opendir(&dd, dir) != FR_OK) return;
    int n = 0;
    while (n < PICK_MAX - pick_builtin && f_readdir(&dd, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & (AM_DIR | AM_HID) || fi.fname[0] == '.') continue;
        if (!strcasecmp(fi.fname, "ext.rom") || strstr(fi.fname, "aros-ext") || strstr(fi.fname, "-ext.bin"))
            continue;   /* extended ROMs: they go with their Kickstarts */
        snprintf(pick_names[n], PICK_NAME, "%s", fi.fname);
        n++;
    }
    f_closedir(&dd);
    for (int i = 1; i < n; i++) {   /* sorted, case-insensitively */
        char t[PICK_NAME];
        memcpy(t, pick_names[i], PICK_NAME);
        int j = i;
        for (; j > 0 && strcasecmp(pick_names[j - 1], t) > 0; j--)
            memcpy(pick_names[j], pick_names[j - 1], PICK_NAME);
        memcpy(pick_names[j], t, PICK_NAME);
    }
    for (int i = 0; i < n; i++) {
        const bool cur = current[0] && !strcasecmp(base(current), pick_names[i]);
        ui_dyn_add(d, pick_names[i], cur ? "now" : "", i, false);
        if (cur) ui_dyn_focus_tag(d, i);
    }
}

static std::string pick_path(const char *dir, int32_t tag) {
    return std::string(dir) + "/" + pick_names[tag];
}

/* The drive, hard disk and CD pickers browse the card: the folders (and ".."
 * up) above the images of the kind, starting in the folder of the one in use.
 * A folder's row opens it in place (ui_dyn_reopen); the list is built again.
 * A big folder (a collection of hundreds of disks) comes a page at a time:
 * a page is gathered by one pass over the folder, the BROWSE_PAGE entries
 * that sort after the previous page's last (folders first, then by name),
 * so no more than a page of names is ever held. */
enum { TAG_UP = -2, TAG_PREV = -3, TAG_NEXT = -4, TAG_DIR = 10000 };
#define BROWSE_PAGE (PICK_MAX - 4)     /* (eject), "..", previous, next */
static char browse_dir[256];
static bool pick_isdir[PICK_MAX];       /* pick_names[i] is a folder */
static int browse_n;                    /* entries on this page */
static int browse_page;                 /* the page shown */
static bool browse_more;                /* a page after it */
static bool browse_into;                /* the next build is a folder or page opened, not the row entered */
static char browse_from[PICK_NAME];     /* the folder ".." left: the cursor goes back to it */

/* Entry order: folders first, then by name, ignoring case. */
static int entry_cmp(bool da, const char *a, bool db, const char *b) {
    if (da != db) return da ? -1 : 1;
    return strcasecmp(a, b);
}

/* The page that follows the entry (after_dir, after) - none: the first: its
 * entries into pick_names, sorted; true if there are more after it. */
static bool gather(int kind, bool have_after, bool after_dir, const char *after) {
    browse_n = 0;
    bool more = false;
    FFDIR dd;
    FILINFO fi;
    if (f_opendir(&dd, browse_dir) != FR_OK) return false;
    while (f_readdir(&dd, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_HID || fi.fname[0] == '.') continue;
        const bool dir = (fi.fattrib & AM_DIR) != 0;
        if (!dir && ui_host_kind(fi.fname, (uint32_t)fi.fsize) != kind) continue;
        if (have_after && entry_cmp(dir, fi.fname, after_dir, after) <= 0) continue;
        /* insert in order, keeping the BROWSE_PAGE smallest */
        int at = browse_n;
        while (at > 0 && entry_cmp(dir, fi.fname, pick_isdir[at - 1], pick_names[at - 1]) < 0) at--;
        if (at >= BROWSE_PAGE) { more = true; continue; }
        if (browse_n == BROWSE_PAGE) more = true; else browse_n++;
        for (int i = browse_n - 1; i > at; i--) {
            memcpy(pick_names[i], pick_names[i - 1], PICK_NAME);
            pick_isdir[i] = pick_isdir[i - 1];
        }
        snprintf(pick_names[at], PICK_NAME, "%s", fi.fname);
        pick_isdir[at] = dir;
    }
    f_closedir(&dd);
    return more;
}

/* Page p: the pages before it gathered in turn (each starts after the last). */
static void gather_page(int kind, int p) {
    char last[PICK_NAME] = "";
    bool last_dir = false, have = false;
    for (int i = 0;; i++) {
        browse_more = gather(kind, have, last_dir, last);
        if (i == p || !browse_more || !browse_n) { browse_page = i; return; }
        snprintf(last, sizeof last, "%s", pick_names[browse_n - 1]);
        last_dir = pick_isdir[browse_n - 1];
        have = true;
    }
}

/* The page that holds `name` (a file of this folder): how many sort before it. */
static int page_of(int kind, const char *name) {
    FFDIR dd;
    FILINFO fi;
    int before = 0;
    if (f_opendir(&dd, browse_dir) != FR_OK) return 0;
    while (f_readdir(&dd, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_HID || fi.fname[0] == '.') continue;
        const bool dir = (fi.fattrib & AM_DIR) != 0;
        if (!dir && ui_host_kind(fi.fname, (uint32_t)fi.fsize) != kind) continue;
        if (entry_cmp(dir, fi.fname, false, name) < 0) before++;
    }
    f_closedir(&dd);
    return before / BROWSE_PAGE;
}

static void browse_start(const char *current, const char *home, int kind) {
    if (browse_into) { browse_into = false; return; }
    browse_page = 0;
    const char *slash = strrchr(current, '/');
    FILINFO fi;
    if (current[0] && slash && slash > current) {
        snprintf(browse_dir, sizeof browse_dir, "%.*s", (int)(slash - current), current);
        if (ui_host_mount() && f_stat(browse_dir, &fi) == FR_OK && (fi.fattrib & AM_DIR)) {
            browse_page = page_of(kind, slash + 1);
            return;
        }
    }
    snprintf(browse_dir, sizeof browse_dir, "%s", home);
    if (f_stat(browse_dir, &fi) != FR_OK) snprintf(browse_dir, sizeof browse_dir, "%s", AMIGA_HOME);
}

static void browse_build(ui_dynrows_t *d, const char *none, const char *current, int kind) {
    ui_dyn_clear(d);
    if (none) ui_dyn_add(d, none, current[0] ? "" : "now", -1, false);
    if (!current[0]) ui_dyn_focus_tag(d, -1);
    if (!ui_host_mount()) return;
    if (strcmp(browse_dir, "/") && browse_dir[0]) ui_dyn_add(d, "../", "up", TAG_UP, false);
    gather_page(kind, browse_page);
    char lbl[UI_DYN_LABEL_LEN];
    if (browse_page > 0) {
        snprintf(lbl, sizeof lbl, "< previous page (%d)", browse_page);
        ui_dyn_add(d, lbl, "", TAG_PREV, false);
    }
    const char *cur = current[0] ? base(current) : "";
    const size_t dl = strlen(browse_dir);
    const bool here = current[0] && !strncasecmp(current, browse_dir, dl) && current[dl] == '/' &&
                      !strchr(current + dl + 1, '/');
    for (int i = 0; i < browse_n; i++) {
        if (pick_isdir[i]) {
            snprintf(lbl, sizeof lbl, "%s/", pick_names[i]);
            ui_dyn_add(d, lbl, "", TAG_DIR + i, false);
            if (browse_from[0] && !strcasecmp(browse_from, pick_names[i])) ui_dyn_focus_tag(d, TAG_DIR + i);
        } else {
            const bool now = here && !strcasecmp(cur, pick_names[i]);
            ui_dyn_add(d, pick_names[i], now ? "now" : "", i, false);
            if (now) ui_dyn_focus_tag(d, i);
        }
    }
    browse_from[0] = 0;
    if (browse_more) {
        snprintf(lbl, sizeof lbl, "next page (%d) >", browse_page + 2);
        ui_dyn_add(d, lbl, "", TAG_NEXT, false);
    }
}

/* A row of a browsing picker: true when it moved the list (a folder, "..", a page). */
static bool browse_key(int32_t tag) {
    if (tag == TAG_UP) {
        char *s = strrchr(browse_dir, '/');
        snprintf(browse_from, sizeof browse_from, "%s", s ? s + 1 : "");
        if (s && s > browse_dir) *s = 0; else snprintf(browse_dir, sizeof browse_dir, "/");
        browse_page = 0;
    } else if (tag == TAG_PREV) {
        if (browse_page > 0) browse_page--;
    } else if (tag == TAG_NEXT) {
        browse_page++;
    } else if (tag >= TAG_DIR && tag - TAG_DIR < browse_n && pick_isdir[tag - TAG_DIR]) {
        const size_t l = strlen(browse_dir);
        snprintf(browse_dir + l, sizeof browse_dir - l, "%s%s", l > 1 ? "/" : "", pick_names[tag - TAG_DIR]);
        browse_page = 0;
    } else {
        return false;
    }
    browse_into = true;
    ui_dyn_reopen();
    return true;
}
static std::string browse_path(int32_t tag) {
    const size_t l = strlen(browse_dir);
    return std::string(browse_dir) + (l > 1 ? "/" : "") + pick_names[tag];
}

/* The Kickstarts: the built-in ones (tags 1000+), then the card's. */
static void kick_build(ui_dynrows_t *d) {
    pick_builtin = 0;
    ui_dyn_clear(d);
    for (unsigned i = 0; i < builtin_rom_count; i++) {
        if (!strcmp(builtin_roms[i].machine, "-")) continue;   /* an extended ROM: goes with its Kickstart */
        const bool cur = Config::kick == builtin_roms[i].id;
        char lbl[64];
        snprintf(lbl, sizeof lbl, "%s (built in)", builtin_roms[i].label);
        ui_dyn_add(d, lbl, cur ? "now" : "", 1000 + (int32_t)i, false);
        if (cur) ui_dyn_focus_tag(d, 1000 + (int32_t)i);
        pick_builtin++;
    }
    /* the card's, after them */
    ui_dynrows_t *const dd = d;
    const uint8_t keep = dd->n;
    pick_build(&tmp, AMIGA_HOME "/kick", NULL, Config::kick == "sd" ? Config::kick_file.c_str() : "");
    for (uint8_t i = 0; i < tmp.n && dd->n < UI_DYN_MAX_ROWS; i++) {
        ui_dyn_add(dd, tmp.label[i], tmp.value[i], tmp.tag[i], false);
        if (tmp.focus_set && tmp.focus_tag == tmp.tag[i]) ui_dyn_focus_tag(dd, tmp.tag[i]);
    }
    (void)keep;
}
static void kick_key(int32_t tag, uint8_t key) {
    if (key || tag < 0) return;
    if (tag >= 1000) {
        Config::kick = builtin_roms[tag - 1000].id;
    } else {
        Config::kick = "sd";
        Config::kick_file = pick_path(AMIGA_HOME "/kick", tag);
    }
    restart("Kickstart");
}
static const char *kick_label(void) { return machine_rom_name(); }

static void drive_key(int drive, int32_t tag, uint8_t key) {
    if (key || browse_key(tag)) return;
    if (tag < 0) {
        machine_eject(drive);
        if (drive == 0) Config::df0.clear();
        say("DF%d: ejected", drive);
        return;
    }
    const std::string p = browse_path(tag);
    say("DF%d: inserting...", drive);
    ui_flush_dirty();
    const bool ok = machine_insert(drive, p.c_str(), false);
    if (ok && drive == 0) Config::df0 = p;
    say(ok ? "DF%d: inserted" : "DF%d: FAILED", drive);
}
static void df_build(ui_dynrows_t *d, int drive) {
    browse_start(machine_disk(drive), AMIGA_HOME "/adf", FILE_DISK);
    browse_build(d, "(eject)", machine_disk(drive), FILE_DISK);
}
static void df0_build(ui_dynrows_t *d) { df_build(d, 0); }
static void df1_build(ui_dynrows_t *d) { df_build(d, 1); }
static void df2_build(ui_dynrows_t *d) { df_build(d, 2); }
static void df3_build(ui_dynrows_t *d) { df_build(d, 3); }
static void df0_key(int32_t tag, uint8_t key) { drive_key(0, tag, key); }
static void df1_key(int32_t tag, uint8_t key) { drive_key(1, tag, key); }
static void df2_key(int32_t tag, uint8_t key) { drive_key(2, tag, key); }
static void df3_key(int32_t tag, uint8_t key) { drive_key(3, tag, key); }
static const char *df_label(int d) { return machine_disk(d)[0] ? base(machine_disk(d)) : "empty"; }
static const char *df0_label(void) { return df_label(0); }
static const char *df1_label(void) { return df_label(1); }
static const char *df2_label(void) { return df_label(2); }
static const char *df3_label(void) { return df_label(3); }

static const ui_option_t opt_drives[] = {
    { "Auto (one per disk of a set)", 0, "Auto" },
    { "1", 1, NULL }, { "2", 2, NULL }, { "3", 3, NULL }, { "4", 4, NULL },
};
static void drives_changed(void) {
    if (machine_apply_drives()) restart("Drives");
}

static const ui_option_t opt_fspeed[] = {
    { "1x (a real drive)", 1, "1x" }, { "2x", 2, NULL }, { "4x", 4, NULL }, { "8x", 8, NULL },
};
static void fspeed_changed(void) { settings_apply_sound(); }
static void warpload_changed(void) { Config::warp_load = sh_bool[B_WARPLOAD]; }

static void hdf_build(ui_dynrows_t *d) {
    browse_start(machine_hdf(0), AMIGA_HOME "/hdf", FILE_HDF);
    browse_build(d, "(none)", machine_hdf(0), FILE_HDF);
}
static void hdf_key(int32_t tag, uint8_t key) {
    if (key || browse_key(tag)) return;
    const std::string p = tag < 0 ? std::string() : browse_path(tag);
    if (!is_gayle() && tag >= 0) Config::machine = MACHINE_A1200;
    const bool ok = machine_set_hdf(0, p.c_str());
    if (ok) { Config::hdf = p; Config::hdf_raw.clear(); }
    restart("Hard disk");
}
static const char *hdf_label(void) { return machine_hdf(0)[0] ? base(machine_hdf(0)) : "none"; }

static bool is_cd32(void) { return Config::machine == MACHINE_CD32; }
static void cd_build(ui_dynrows_t *d) {
    browse_start(machine_cd(), AMIGA_HOME "/cd", FILE_CD);
    browse_build(d, "(empty)", machine_cd(), FILE_CD);
}
static void cd_key(int32_t tag, uint8_t key) {
    if (key || browse_key(tag)) return;
    const std::string p = tag < 0 ? std::string() : browse_path(tag);
    const bool ok = machine_set_cd(p.c_str());
    if (ok) Config::cd = p;
    say(ok ? "CD: %s" : "CD: FAILED %s", p.empty() ? "out" : base(p.c_str()));
}
static const char *cd_label(void) { return machine_cd()[0] ? base(machine_cd()) : "empty"; }

/* ── snapshots ───────────────────────────────────────────────────────── */

static const char *slot_label(void) {
    static char b[16];
    snprintf(b, sizeof b, "slot %u", (unsigned)Config::persist_slot);
    return b;
}
static void snap_save(void) {
    say("Saving %s...", slot_label());
    ui_flush_dirty();
    const bool ok = Snap::save(Snap::slotPath(Config::persist_slot), Snap::defaultName());
    say("Save %s %s", slot_label(), ok ? "done" : "FAILED");
}
static void snap_load(void) {
    say("Loading %s...", slot_label());
    ui_flush_dirty();
    std::string err, warn;
    const bool ok = Snap::load(Snap::slotPath(Config::persist_slot), err, warn);
    say("%s", ok ? (warn.empty() ? "Loaded" : warn.c_str()) : err.c_str());
}

/* ── sound, input, display ───────────────────────────────────────────── */

static void volume_changed(void) { settings_apply_sound(); }
static const ui_option_t opt_audio[] = {
    { "HDMI and the board's output", 0, "Both" },
    { "HDMI only",                   1, "HDMI" },
    { "Board's output only (DVI)",   2, "Board" },
};
static void audio_changed(void) { settings_apply_sound(); }
#if AMIGA_DVI
static const ui_option_t *const unused_opt_audio __attribute__((unused)) = opt_audio;
#endif

static const ui_option_t opt_afilter[] = {
    { "Auto (by the machine)", 0, "Auto" },
    { "A500 (RC + LED filter)", 1, "A500" },
    { "A1200 (LED filter)",    2, "A1200" },
    { "Off",                   3, NULL },
};
static const ui_option_t opt_stereo[] = {
    { "100% (the Amiga's)", 100, "100%" }, { "75%", 75, NULL }, { "50%", 50, NULL },
    { "25%", 25, NULL }, { "Mono", 0, NULL },
};
static const ui_option_t opt_dsound[] = {
    { "Off", 0, NULL }, { "Quiet", 1, NULL }, { "Normal", 2, NULL }, { "Loud", 3, NULL },
};

static void cursor_changed(void) { Config::CursorAsJoy = sh_bool[B_CURSOR]; }
static void keymouse_changed(void) { Config::KeyAsMouse = sh_bool[B_KEYMOUSE]; }
static void swap_changed(void) { Config::joy_swap = sh_bool[B_SWAP]; }
/* Mouse speed 1..10: a quarter of the mouse's counts a step (4: 1:1) */
static void mouse_changed(void) { Config::mouse_sens = (uint16_t)(sh_mouse * 64); }

static void video_changed(void) {
    Config::vcentre = sh_bool[B_VCENTRE];
    Config::frame_skip = sh_bool[B_SKIP];
    Config::disk_led = sh_bool[B_LED];
    Config::meter = sh_bool[B_METER];
    settings_apply_video();
}

static const ui_option_t opt_hpos[] = {
    { "Centred", 0, NULL }, { "Left overscan", 1, "Wide" },
};

static const ui_option_t opt_vmode[] = {
    { "720x576 50 Hz (all of it)",   VM_720x576_50, "576p50" },
    { "640x480 60 Hz (most displays)", VM_640x480_60, "480p60" },
    { "720x480 60 Hz",               VM_720x480_60, "480p60W" },
    { "800x600 60 Hz (framed)",      VM_800x600_60, "600p60" },
};
static uint8_t sh_vmode;
static void vmode_changed(void) {
    if (video_is_vga()) Config::vga_vmode = sh_vmode; else Config::hdmi_vmode = sh_vmode;
    settings_save();
    say("Video mode: restarting the board...");
    ui_flush_dirty();
    sleep_ms(300);
    frank_reboot_clean(false);
}

static void save_action(void) {
    say(settings_save() ? "Saved to " FRANK_INI : "Could not write " FRANK_INI);
}

/* ── the tree ────────────────────────────────────────────────────────── */

static const ui_node_t machine_kids[] = {
    UI_RADIO("Model",     &sh_model, opt_model, model_changed),
    UI_DYN  ("Kickstart", kick_build, kick_key, kick_label),
    { "Chip RAM", K_RADIO, UI_COUNT(opt_a600chip), &Config::a600_chip, opt_a600chip, NULL, is_a600,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, a600chip_changed },
    { "Fast RAM", K_RADIO, UI_COUNT(opt_fast), &Config::fast_ram, opt_fast, NULL, is_gayle,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, fast_changed },
    { "Chip bus", K_RADIO, UI_COUNT(opt_bus), &Config::chip_bus, opt_bus, NULL, is_aga,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, bus_changed },
    UI_ACTION("Reset (Ctrl-Amiga-Amiga)", reset_action),
    UI_ACTION("Cold start",               cold_action),
};

static const ui_node_t drive_kids[] = {
    UI_DYN  ("DF0",       df0_build, df0_key, df0_label),
    UI_DYN  ("DF1",       df1_build, df1_key, df1_label),
    UI_DYN  ("DF2",       df2_build, df2_key, df2_label),
    UI_DYN  ("DF3",       df3_build, df3_key, df3_label),
    UI_RADIO("Drives",    &Config::drives, opt_drives, drives_changed),
    UI_RADIO("Floppy speed", &Config::floppy_speed, opt_fspeed, fspeed_changed),
    UI_BOOL ("Warp while loading", &sh_bool[B_WARPLOAD], warpload_changed),
    UI_DYN  ("Hard disk", hdf_build, hdf_key, hdf_label),
    { "CD", K_DYNAMIC, 0, NULL, NULL, NULL, is_cd32, NULL, cd_build, cd_key, 0, 0, 0, cd_label, NULL, NULL },
};

static const ui_node_t snap_kids[] = {
    UI_INT("Slot", &Config::persist_slot, 1, SNAP_SLOTS, 1, NULL),
    UI_ACTIONV("Save snapshot", snap_save, slot_label),
    UI_ACTIONV("Load snapshot", snap_load, slot_label),
};

static const ui_node_t audio_kids[] = {
    UI_INT("Volume", &Config::volume, 0, 16, 1, volume_changed),
#if !AMIGA_DVI                       /* the DVI build has the board's output only */
    UI_RADIO("Output", &Config::audio_out, opt_audio, audio_changed),
#endif
    UI_RADIO("Filter",            &Config::audio_filter, opt_afilter, audio_changed),
    UI_RADIO("Stereo separation", &Config::stereo_sep,   opt_stereo,  audio_changed),
    UI_RADIO("Drive sound",       &Config::drive_sound,  opt_dsound,  audio_changed),
};

static const ui_node_t input_kids[] = {
    UI_BOOL("Arrow keys as joystick", &sh_bool[B_CURSOR], cursor_changed),
    UI_BOOL("Keypad as mouse",        &sh_bool[B_KEYMOUSE], keymouse_changed),
    UI_BOOL("Swap the pads' ports",   &sh_bool[B_SWAP], swap_changed),
    UI_INT ("Mouse speed",            &sh_mouse, 1, 10, 1, mouse_changed),
    UI_BOOL("Invert mouse Y",         &Config::mouse_invert, NULL),
};

static const ui_option_t opt_crt[] = {
    { "Off", 0, NULL }, { "Scanlines", 1, NULL }, { "Scanlines + grille", 2, "Grille" },
};
/* the CRT look (frank-nes's): the HSTX output's */
static bool has_crt(void) {
#if defined(VIDEO_PIO) || AMIGA_COMPOSITE
    return false;
#else
    return !video_is_vga();
#endif
}
static bool crt_on(void) { return Config::crt != 0; }
/* scanlines on the other outputs (pico-amiga's): PIO HDMI and VGA */
static bool has_scan(void) { return !AMIGA_COMPOSITE && !has_crt(); }
static const ui_option_t opt_scan[] = {
    { "Off", 0, NULL }, { "Light", 1, NULL }, { "Dark", 2, NULL },
};
static bool is_vga(void) { return video_is_vga(); }
static const ui_option_t opt_vgacol[] = {
    { "Dither 2x2",   0, NULL }, { "Dither 4x4", 3, NULL },
    { "Checkerboard", 1, NULL }, { "Solid",      2, NULL },
};

static const ui_option_t opt_tv[] = { { "PAL (50 Hz)", 0, "PAL" }, { "NTSC (60 Hz)", 1, "NTSC" } };
static bool is_composite(void) { return AMIGA_COMPOSITE; }
static bool not_composite(void) { return !AMIGA_COMPOSITE; }
static void tv_changed(void) {
    settings_save();
    say("TV system: restarting the board...");
    ui_flush_dirty();
    sleep_ms(300);
    frank_reboot_clean(false);
}

static const ui_node_t display_kids[] = {
    { "Video mode", K_RADIO, UI_COUNT(opt_vmode), &sh_vmode, opt_vmode, NULL, not_composite,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, vmode_changed },
    { "TV system", K_RADIO, UI_COUNT(opt_tv), &Config::tv_ntsc, opt_tv, NULL, is_composite,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, tv_changed },
    UI_RADIO("Position",          &Config::hpos, opt_hpos, settings_apply_video),
    UI_BOOL("Centre vertically",  &sh_bool[B_VCENTRE], video_changed),
    UI_BOOL("Skip late frames",   &sh_bool[B_SKIP], video_changed),
    UI_BOOL("Drive icon",         &sh_bool[B_LED], video_changed),
    UI_BOOL("Performance meter",  &sh_bool[B_METER], video_changed),
    { "CRT effect", K_RADIO, UI_COUNT(opt_crt), &Config::crt, opt_crt, NULL, has_crt,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, settings_apply_video },
    { "Scanlines", K_INT, 0, &Config::crt_strength, NULL, NULL, has_crt,
      NULL, NULL, NULL, 0, 10, 1, NULL, crt_on, settings_apply_video },
    { "Scanlines", K_RADIO, UI_COUNT(opt_scan), &Config::scanlines, opt_scan, NULL, has_scan,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, settings_apply_video },
    { "VGA colours", K_RADIO, UI_COUNT(opt_vgacol), &Config::vga_colour, opt_vgacol, NULL, is_vga,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, settings_apply_video },
};

static const ui_node_t root[] = {
    UI_SUB("Machine",     machine_kids, NULL),
    UI_SUB("Drives",      drive_kids,   NULL),
    UI_SUB("Snapshots",   snap_kids,    NULL),
    UI_SUB("Audio",       audio_kids,   NULL),
    UI_SUB("Input",       input_kids,   NULL),
    UI_SUB("Display",     display_kids, NULL),
    UI_ACTION("Save settings to the card", save_action),
};

const ui_node_t *ui_root_nodes(void) {
    sync_shadows();                  /* the menu opens: the values as they are */
    sh_vmode = (uint8_t)(video_is_vga() ? Config::vga_vmode : Config::hdmi_vmode);
    return root;
}
uint8_t ui_root_count(void) { return UI_COUNT(root); }

const char *ui_machine_line(void) {
    static char buf[64];
    const char *disk = machine_hdf(0)[0] ? machine_hdf(0) : machine_disk(0);
    snprintf(buf, sizeof buf, "%s  %s", machine_name(), disk[0] ? base(disk) : "");
    return buf;
}

}  // extern "C"
