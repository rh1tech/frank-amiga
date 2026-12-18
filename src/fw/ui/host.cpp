/*
 * frank-amiga (one chip) — what the shared menus need from this build
 * (src/ui/ui_host.h): the card, what a file is, what Enter on it does.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 *   a floppy (.adf, .dms, .adz)  into DF0..DF3, or boots (the drives
 *                                emptied, it in DF0, a cold start)
 *   a disk set (.m3u)            boots its first disk, the rest to swap
 *   a Kickstart (256/512 KB)     the machine's ROM, a cold start
 *   a hard disk (.hdf)           the IDE master: on an A600 or A1200
 *   an archive (.lha, .lzh) or   WHDLoad's way: built into a hard disk
 *   an Amiga program             image once, booted on the A1200 (A600)
 *   a CD (.iso, .cue)            the CD32's disc (the machine becomes one)
 *   a snapshot (.pas)            the machine as it was saved
 */
#include "ui_host.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <string>

#include "frank/psram.h"
#include "ff.h"

#include "app/Config.h"
#include "fw_main.h"
#include "machine.h"
#include "settings.h"
#include "snapshot.h"
#include "ui_dialog.h"
#include "ui_model.h"

static uint8_t entries_mem[40 * 1024] FRANK_PSRAM_BSS __attribute__((aligned(4)));
static uint8_t dyn_mem[sizeof(ui_dynrows_t)] FRANK_PSRAM_BSS __attribute__((aligned(4)));

extern "C" {

void *ui_host_psram_entries(size_t bytes) { return bytes <= sizeof entries_mem ? entries_mem : NULL; }
void *ui_host_psram_dyn(size_t bytes) { return bytes <= sizeof dyn_mem ? dyn_mem : NULL; }

bool ui_host_mount(void) { return fw_card() || fw_card_remount(); }
bool ui_host_remount(void) { return fw_card_remount(); }

static bool ends_with(const char *s, const char *ext) {
    const size_t n = strlen(s), m = strlen(ext);
    return n > m && !strcasecmp(s + n - m, ext);
}

int ui_host_kind(const char *name, uint32_t size) {
    if (ends_with(name, ".adf") || ends_with(name, ".dms") || ends_with(name, ".adz") ||
        ends_with(name, ".ipf") || ends_with(name, ".scp")) return FILE_DISK;
    if (ends_with(name, ".m3u")) return FILE_SET;
    if (ends_with(name, ".hdf")) return FILE_HDF;
    if (ends_with(name, ".pas")) return FILE_STATE;
    if (ends_with(name, ".iso") || ends_with(name, ".cue")) return FILE_CD;
    if (ends_with(name, ".lha") || ends_with(name, ".lzh")) return FILE_ARCHIVE;
    if (ends_with(name, ".rom") || ends_with(name, ".bin") || ends_with(name, ".a500") ||
        ends_with(name, ".a600") || ends_with(name, ".a1200") || ends_with(name, ".cd32"))
        if (size == 262144u || size == 524288u) return FILE_KICK;
    if (size == 262144u || size == 524288u) return FILE_KICK;
    if (ends_with(name, ".exe") || ends_with(name, ".run")) return FILE_ARCHIVE;
    return FILE_OTHER;
}

const char *ui_host_kind_label(int kind) {
    switch (kind) {
    case FILE_DISK:    return "Floppy disk";
    case FILE_SET:     return "Disk set";
    case FILE_KICK:    return "Kickstart ROM";
    case FILE_HDF:     return "Hard disk image";
    case FILE_STATE:   return "Snapshot";
    case FILE_CD:      return "CD image";
    case FILE_ARCHIVE: return "WHDLoad / program";
    default:           return "File";
    }
}

/* A cold start with the machine Config describes, the disks kept. */
static bool cold(void) { return machine_apply_kickstart(); }

static bool is_gayle(void) { return Config::machine == MACHINE_A600 || Config::machine == MACHINE_A1200; }

int ui_host_activate(const char *path, int kind, void (*show)(const char *what)) {
    bool ok = false;
    switch (kind) {
    case FILE_DISK: {
        static const char *const btns[5] = { "DF0", "DF1", "DF2", "DF3", "Boot" };
        const int c = ui_choice("Put the disk into", btns, 5, 0, -1);
        if (c < 0) return -1;
        if (c < 4) {
            show("Inserting...");
            ok = machine_insert(c, path, false);
            if (ok && c == 0) Config::df0 = path;
        } else {
            show("Booting...");
            for (int d = 0; d < 4; d++) machine_eject(d);
            ok = machine_insert(0, path, false);
            if (ok) Config::df0 = path;
            if (ok && Config::machine == MACHINE_CD32) Config::machine = MACHINE_A500;
            ok = ok && cold();
        }
        break;
    }
    case FILE_SET:
        if (!ui_confirm("Boot this disk set?\nIts first disk goes into DF0.", "Disk set", true)) return -1;
        show("Booting...");
        ok = machine_load_set(path, 0);
        if (ok) { Config::df0 = path; Config::df0_disk = 0; machine_apply_drives(); ok = cold(); }
        break;
    case FILE_KICK:
        if (!ui_confirm("Restart the Amiga with\nthis Kickstart?", "Kickstart", true)) return -1;
        show("Restarting...");
        Config::kick = "sd";
        Config::kick_file = path;
        ok = cold();
        break;
    case FILE_HDF:
        if (!ui_confirm(is_gayle() ? "Make it the hard disk?\nThe Amiga cold-starts."
                                   : "Make it the hard disk?\nThe Amiga becomes an A1200.", "Hard disk", true))
            return -1;
        show("Restarting...");
        if (!is_gayle()) Config::machine = MACHINE_A1200;
        ok = machine_set_hdf(0, path);
        if (ok) { Config::hdf = path; Config::hdf_raw.clear(); ok = cold(); }
        break;
    case FILE_ARCHIVE: {
        if (!ui_confirm("Boot it as a hard disk?\n(built once, WHDLoad's way)", "WHDLoad", true)) return -1;
        show("Building the hard disk...");
        if (!is_gayle()) Config::machine = MACHINE_A1200;
        char msg[96];
        ok = machine_boot_lha(path, msg, sizeof msg);
        if (ok) ok = cold();
        if (msg[0]) ui_toast(msg, !ok, 2500);
        break;
    }
    case FILE_CD:
        if (!ui_confirm("Put the disc into the CD32?", "CD32", true)) return -1;
        show("Restarting...");
        Config::machine = MACHINE_CD32;
        ok = machine_set_cd(path);
        if (ok) { Config::cd = path; ok = cold(); }
        break;
    case FILE_STATE: {
        if (!ui_confirm("Load this snapshot?\nThe machine as it is now is lost.", "Snapshot", true)) return -1;
        show("Loading...");
        std::string err, warn;
        ok = Snap::load(path, err, warn);
        if (!ok && !err.empty()) ui_toast(err.c_str(), true, 2500);
        else if (!warn.empty()) ui_toast(warn.c_str(), false, 2500);
        break;
    }
    default:
        return -1;
    }
    if (ok) settings_save();
    return ok ? 1 : 0;
}

}  // extern "C"
