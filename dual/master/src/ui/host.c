/*
 * frank-amiga, two chips — master: what the shared menus (src/ui) need from
 * this build (src/ui/ui_host.h): the card, what a file is, what Enter on it
 * does. A disk image goes into DF0 or DF1 or boots, a Kickstart or a
 * hard-disk image restarts the Amiga with it, a savestate loads.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ui_host.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "media.h"
#include "ui_browser.h"
#include "ui_dialog.h"
#include "ui_psram.h"

void *ui_host_psram_entries(size_t bytes) { return bytes <= 0xA000u ? UI_PSRAM_ENTRIES : NULL; }
void *ui_host_psram_dyn(size_t bytes) { (void)bytes; return UI_PSRAM_DYN; }

bool ui_host_mount(void) { return media_mount(); }
bool ui_host_remount(void) { return media_remount(); }

static bool ends_with(const char *s, const char *ext) {
    const size_t n = strlen(s), m = strlen(ext);
    return n > m && !strcasecmp(s + n - m, ext);
}

int ui_host_kind(const char *name, uint32_t size) {
    if (ends_with(name, ".adf") || ends_with(name, ".ipf") || ends_with(name, ".scp")) return FILE_DISK;
    if (ends_with(name, ".hdf")) return FILE_HDF;
    if (ends_with(name, ".sav")) return FILE_STATE;
    if (size == 262144u || size == 524288u) return FILE_KICK;
    return FILE_OTHER;
}

const char *ui_host_kind_label(int kind) {
    switch (kind) {
    case FILE_DISK:  return "Floppy disk";
    case FILE_KICK:  return "Kickstart ROM";
    case FILE_HDF:   return "Hard disk image";
    case FILE_STATE: return "Savestate";
    default:         return "File";
    }
}

int ui_host_activate(const char *path, int kind, void (*show)(const char *what)) {
    bool ok = false;
    switch (kind) {
    case FILE_DISK: {
        static const char *const btns[3] = { "DF0", "DF1", "Boot" };
        const int c = ui_choice("Put the disk into", btns, 3, 0, -1);
        if (c < 0) return -1;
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
        if (!ui_confirm("Restart the Amiga with\nthis Kickstart?", "Kickstart", true)) return -1;
        show("Restarting...");
        ui_set_kick(path);
        ok = media_boot();
        break;
    case FILE_HDF:
        if (!ui_confirm("Make it the hard disk?\nThe Amiga cold-starts.", "Hard disk", true)) return -1;
        show("Restarting...");
        ok = media_set_hdf(path);
        break;
    case FILE_STATE:
        if (!ui_confirm("Load this savestate?\nThe machine as it is now is lost.", "Savestate", true)) return -1;
        show("Loading...");
        ok = media_state_file(true, path);
        break;
    default:
        return -1;
    }
    return ok ? 1 : 0;
}
