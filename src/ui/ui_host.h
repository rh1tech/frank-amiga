/*
 * frank-amiga — what the shared menus (src/ui) need from the build they run
 * in: the card, what a file is, what Enter on it does, the PSRAM they keep
 * their tables in. The one-chip build implements it in src/fw/ui/, the
 * two-chip master in dual/master/src/ui/.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What a file is (the browser's entry kinds); FILE_OTHER does nothing. */
typedef enum {
    FILE_DIR, FILE_DISK, FILE_KICK, FILE_HDF, FILE_STATE, FILE_CD, FILE_ARCHIVE,
    FILE_SET, FILE_OTHER
} file_kind_t;

/* The folder the browser opens first. */
#define UI_HOST_HOME "/amiga"

bool ui_host_mount(void);     /* the card is mounted (mounts it if not) */
bool ui_host_remount(void);   /* mount it again (a card swapped) */
/* What a file is, by its name and size. */
int ui_host_kind(const char *name, uint32_t size);
/* "Floppy disk", "Kickstart ROM", ... */
const char *ui_host_kind_label(int kind);
/* Enter on a file of that kind: asks what to do (ui_dialog.h), says what it
 * does through show() before the work, does it. 1 done, 0 failed, -1 cancelled. */
int ui_host_activate(const char *path, int kind, void (*show)(const char *what));
/* `bytes` of PSRAM for the browser's listing (the same block every call). */
void *ui_host_psram_entries(size_t bytes);
/* `bytes` of PSRAM for the settings' dynamic rows (ui_nav.c). */
void *ui_host_psram_dyn(size_t bytes);

#ifdef __cplusplus
}
#endif
