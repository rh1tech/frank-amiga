/*
 * frank-amiga — master: the settings menu (F12), as a frank-dino UI tree.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The values and the option model are frank-dino's src/ui/ui_tree.c
 * (ported from pico-speccy); the tree is this machine's. A node's slot is
 * a byte: settings kept wider than that (memory, volume, the video
 * standard, which restarts the board) go through a shadow byte filled
 * when the menu opens, and the node's changed() applies the new value.
 * Changes take effect at once, as frank-dino's do; those that need the
 * Amiga restarted restart it (a cold start, behind the menu).
 */
#include "ui_model.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "pico/stdlib.h"

#include "audio/audio.h"
#include "link_stream.h"
#include "media.h"
#include "osd.h"
#include "stream.h"
#include "usb_amiga.h"
#include "menu.h"
#include "ui_psram.h"
#include "ui_render.h"
#include "ui_browser.h"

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

static uint8_t sh_model, sh_mem, sh_video, sh_volume;

static const uint16_t mem_kb[][2] = {
    { 512, 0 }, { 512, 512 }, { 1024, 0 }, { 1024, 512 }, { 2048, 0 },
};

static void sync_shadows(void) {
    sh_model = media_config.a1200;
    sh_mem = 0;
    for (uint8_t i = 0; i < sizeof mem_kb / sizeof mem_kb[0]; i++)
        if (mem_kb[i][0] == media_config.chip_kb && mem_kb[i][1] == media_config.slow_kb)
            sh_mem = i;
    sh_video = media_config.ntsc;
    sh_volume = (uint8_t)(audio_get_volume() / 16u);
}

/* A cold start with the configuration as it now is (behind the menu). */
static void restart(const char *what) {
    say("%s: restarting...", what);
    ui_flush_dirty();
    const bool ok = media_boot();
    say(ok ? "%s: restarted" : "%s: restart FAILED", what);
}

/* ── Machine ─────────────────────────────────────────────────────────── */

/* A Kickstart chosen: AROS takes aros-ext.bin with it; others have none. */
void ui_set_kick(const char *path) {
    snprintf(media_config.kick, sizeof media_config.kick, "0:%s", path);
    media_config.ext[0] = 0;
    const char *b = base(path);
    if (strstr(b, "aros") && !strstr(b, "ext")) {
        char ext[300];
        snprintf(ext, sizeof ext, "0:%.*saros-ext.bin", (int)(b - path), path);
        FILINFO fi;
        if (f_stat(ext, &fi) == FR_OK)
            snprintf(media_config.ext, sizeof media_config.ext, "%s", ext);
    }
}

static unsigned kick_version(const char *path) {
    FIL f;
    uint8_t h[16];
    UINT n = 0;
    if (f_open(&f, path, FA_READ) != FR_OK) return 0;
    const bool ok = f_read(&f, h, sizeof h, &n) == FR_OK && n == sizeof h;
    f_close(&f);
    return ok ? (unsigned)(h[12] << 8 | h[13]) : 0;
}

static const ui_option_t opt_model[] = {
    { "Amiga 500 (OCS, 68000)",    0, "A500"  },
    { "Amiga 1200 (AGA, 68EC020)", 1, "A1200" },
};

/* An A1200 needs Kickstart 3.x (V39+): with an older one it gets AROS. */
static void model_changed(void) {
    media_config.a1200 = sh_model != 0;
    if (media_config.a1200 && media_mount() && !strstr(media_config.kick, "aros") &&
        kick_version(media_config.kick) < 39) {
        FILINFO fi;
        if (f_stat("0:/amiga/kick/aros-rom.bin", &fi) == FR_OK)
            ui_set_kick("/amiga/kick/aros-rom.bin");
    }
    media_save_ini();
    restart(media_config.a1200 ? "A1200" : "A500");
}

static const ui_option_t opt_mem[] = {
    { "512 KB chip",                 0, "512K"      },
    { "512 KB chip + 512 KB slow",   1, "512K+512K" },
    { "1 MB chip",                   2, "1M"        },
    { "1 MB chip + 512 KB slow",     3, "1M+512K"   },
    { "2 MB chip",                   4, "2M"        },
};

static void mem_changed(void) {
    media_config.chip_kb = mem_kb[sh_mem][0];
    media_config.slow_kb = mem_kb[sh_mem][1];
    media_save_ini();
    restart("Memory");
}

static bool is_a500(void) { return !media_config.a1200; }
static bool is_a1200(void) { return media_config.a1200; }

static const char *mem_a1200(void) { return "2M+2M fast"; }

static const ui_option_t opt_video[] = {
    { "PAL (50 Hz)",  0, "PAL"  },
    { "NTSC (60 Hz)", 1, "NTSC" },
};

static void video_changed(void) {
    say("Restarting the board...");
    ui_flush_dirty();
    media_set_standard(sh_video != 0);       /* saves, reboots the board */
}

static void reset_action(void) {
    stream_input(LINK_EV_RESET, 0, 0, 0);    /* delivered when the Amiga runs on */
    say("Ctrl-Amiga-Amiga: when the menu closes");
}

static void cold_action(void) { restart("Cold start"); }

/* ── file pickers (Kickstart, disks, hard disk) ──────────────────────── */

#define PICK_MAX   (UI_DYN_MAX_ROWS - 1)
#define PICK_NAME  128
static char (*const pick_names)[PICK_NAME] = (char (*)[PICK_NAME])(UI_PSRAM_BASE + 0xC000u);

/* Rows: "(eject)" first where there is one (tag -1), then the files of
 * `dir` (tags index pick_names). */
static void pick_build(ui_dynrows_t *d, const char *dir, const char *none,
                       const char *current) {
    ui_dyn_clear(d);
    if (none) ui_dyn_add(d, none, current[0] ? "" : "now", -1, false);
    if (!current[0]) ui_dyn_focus_tag(d, -1);
    if (!media_mount()) return;
    char path[64];
    snprintf(path, sizeof path, "0:%s", dir);
    FFDIR dd;
    FILINFO fi;
    if (f_opendir(&dd, path) != FR_OK && (!media_remount() || f_opendir(&dd, path) != FR_OK))
        return;
    int n = 0;
    while (n < PICK_MAX && f_readdir(&dd, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & (AM_DIR | AM_HID) || fi.fname[0] == '.') continue;
        /* AROS's extended ROM goes with its Kickstart (ui_set_kick()) */
        if (!none && strstr(fi.fname, "aros-ext")) continue;
        snprintf(pick_names[n], PICK_NAME, "%s", fi.fname);
        n++;
    }
    f_closedir(&dd);
    /* sorted, case-insensitively (a few dozen names: insertion sort) */
    for (int i = 1; i < n; i++) {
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

static void pick_path(char *dst, size_t cap, const char *dir, int32_t tag) {
    snprintf(dst, cap, "%s/%s", dir, pick_names[tag]);
}

static void kick_build(ui_dynrows_t *d) { pick_build(d, "/amiga/kick", NULL, media_config.kick); }
static void kick_key(int32_t tag, uint8_t key) {
    if (key || tag < 0) return;
    char p[200];
    pick_path(p, sizeof p, "/amiga/kick", tag);
    ui_set_kick(p);
    restart("Kickstart");
}
static const char *kick_label(void) { return base(media_config.kick); }

static void drive_key(int drive, int32_t tag, uint8_t key) {
    if (key) return;
    char p[200];
    if (tag < 0) snprintf(p, sizeof p, "none");
    else pick_path(p, sizeof p, "/amiga/adf", tag);
    say(tag < 0 ? "DF%d: ejecting..." : "DF%d: inserting...", drive);
    ui_flush_dirty();
    const bool ok = media_insert(drive, p);
    say(ok ? (tag < 0 ? "DF%d: ejected" : "DF%d: inserted") : "DF%d: FAILED", drive);
}
static void df0_build(ui_dynrows_t *d) { pick_build(d, "/amiga/adf", "(eject)", media_config.df0); }
static void df1_build(ui_dynrows_t *d) { pick_build(d, "/amiga/adf", "(eject)", media_config.df1); }
static void df0_key(int32_t tag, uint8_t key) { drive_key(0, tag, key); }
static void df1_key(int32_t tag, uint8_t key) { drive_key(1, tag, key); }
static const char *df0_label(void) { return media_config.df0[0] ? base(media_config.df0) : "empty"; }
static const char *df1_label(void) { return media_config.df1[0] ? base(media_config.df1) : "empty"; }

static void hdf_build(ui_dynrows_t *d) { pick_build(d, "/amiga/hdf", "(none)", media_config.hdf); }
static void hdf_key(int32_t tag, uint8_t key) {
    if (key) return;
    char p[200];
    if (tag < 0) snprintf(p, sizeof p, "none");
    else pick_path(p, sizeof p, "/amiga/hdf", tag);
    say("Hard disk: restarting...");
    ui_flush_dirty();
    const bool ok = media_set_hdf(p);        /* saves, cold start */
    say(ok ? "Hard disk: restarted" : "Hard disk: FAILED");
}
static const char *hdf_label(void) { return media_config.hdf[0] ? base(media_config.hdf) : "none"; }

static const ui_option_t opt_floppy[] = {
    { "Turbo (as fast as DMA asks)", 0, "Turbo" },
    { "Real drive speed",            1, "Real"  },
};
static void floppy_changed(void) { media_set_floppy(media_config.floppy_real); }

/* ── savestates ──────────────────────────────────────────────────────── */

/* /amiga/states/<hard disk, or DF0's disk>.sav */
static void state_path(char *dst, size_t cap) {
    const char *src = media_config.hdf[0] ? media_config.hdf : media_config.df0;
    char name[64];
    snprintf(name, sizeof name, "%s", src[0] ? base(src) : "state");
    char *dot = strrchr(name, '.');
    if (dot && dot != name) *dot = 0;
    snprintf(dst, cap, "/amiga/states/%s.sav", name);
}

static const char *state_label(void) {
    static char p[96];
    state_path(p, sizeof p);
    return base(p);
}

static void state_do(bool load) {
    char p[96];
    state_path(p, sizeof p);
    if (!load && media_mount()) f_mkdir("0:/amiga/states");
    say(load ? "Loading %s..." : "Saving %s...", base(p));
    ui_flush_dirty();
    const bool ok = media_state_file(load, p);
    say("%s %s %s", load ? "Load" : "Save", base(p), ok ? "done" : "FAILED");
}
static void save_action(void) { state_do(false); }
static void load_action(void) { state_do(true); }

/* ── audio, input, display ───────────────────────────────────────────── */

static void volume_changed(void) { audio_set_volume((uint32_t)sh_volume * 16u); }

static const ui_option_t opt_joykeys[] = {
    { "Off",                           JOYKEYS_OFF,    NULL     },
    { "Arrows (Right Ctrl/Alt fire)",  JOYKEYS_ARROWS, "Arrows" },
    { "Numpad (0 / . fire)",           JOYKEYS_NUMPAD, "Numpad" },
};

static void meter_changed(void) { osd_meter_set(media_config.meter); }

static void save_ini_action(void) {
    say(media_save_ini() ? "Saved to frank-amiga.ini" : "Could not write frank-amiga.ini");
}

/* ── the tree ────────────────────────────────────────────────────────── */

static const ui_node_t machine_kids[] = {
    UI_RADIO("Model",     &sh_model, opt_model, model_changed),
    UI_DYN  ("Kickstart", kick_build, kick_key, kick_label),
    /* One memory row: the choice on an A500, the fixed A1200 one else. */
    { "Memory", K_RADIO, UI_COUNT(opt_mem), &sh_mem, opt_mem, NULL, is_a500,
      NULL, NULL, NULL, 0, 0, 0, NULL, NULL, mem_changed },
    { "Memory", K_ACTION, 0, NULL, NULL, NULL, is_a1200,
      NULL, NULL, NULL, 0, 0, 0, mem_a1200, NULL, NULL },
    UI_RADIO("Video",     &sh_video, opt_video, video_changed),
    UI_ACTION("Reset (Ctrl-Amiga-Amiga)", reset_action),
    UI_ACTION("Cold start",               cold_action),
};

static const ui_node_t drive_kids[] = {
    UI_DYN  ("DF0",       df0_build, df0_key, df0_label),
    UI_DYN  ("DF1",       df1_build, df1_key, df1_label),
    UI_DYN  ("Hard disk", hdf_build, hdf_key, hdf_label),
    UI_RADIO("Floppy speed", (uint8_t *)&media_config.floppy_real, opt_floppy, floppy_changed),
};

static const ui_node_t state_kids[] = {
    UI_ACTIONV("Save state", save_action, state_label),
    UI_ACTIONV("Load state", load_action, state_label),
};

static const ui_node_t audio_kids[] = {
    UI_INT("Volume", &sh_volume, 0, 16, 1, volume_changed),
};

static const ui_node_t input_kids[] = {
    UI_RADIO("Joystick keys", &media_config.joykeys, opt_joykeys, NULL),
};

static const ui_node_t display_kids[] = {
    UI_BOOL("Performance meter", (uint8_t *)&media_config.meter, meter_changed),
};

static const ui_node_t root[] = {
    UI_SUB("Machine",     machine_kids, NULL),
    UI_SUB("Drives",      drive_kids,   NULL),
    UI_SUB("Savestates",  state_kids,   NULL),
    UI_SUB("Audio",       audio_kids,   NULL),
    UI_SUB("Input",       input_kids,   NULL),
    UI_SUB("Display",     display_kids, NULL),
    UI_ACTION("Save settings to the card", save_ini_action),
};

const ui_node_t *ui_root_nodes(void) {
    sync_shadows();                  /* the menu opens: the values as they are */
    return root;
}
uint8_t ui_root_count(void) { return UI_COUNT(root); }

const char *ui_machine_line(void) {
    static char buf[48];
    snprintf(buf, sizeof buf, "%s  %s", media_config.a1200 ? "A1200" : "A500",
             media_config.hdf[0] ? base(media_config.hdf) :
             media_config.df0[0] ? base(media_config.df0) : "");
    return buf;
}
