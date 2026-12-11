/*
 * frank-amiga — master: Kickstart and disks from the microSD to the slave.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Configuration: 0:/amiga/frank-amiga.ini, lines of key=path:
 *   kick=/amiga/kick/kick13.rom     Kickstart (256 or 512 KB)
 *   ext=/amiga/kick/aros-ext.bin    optional extended ROM (AROS)
 *   df0=/amiga/adf/workbench.adf    optional disk in DF0
 *   df1=/amiga/adf/disk2.adf        optional disk in DF1 (connects DF1)
 *   drives=2                        DF1 connected even with no disk
 *   chip=512                        chip RAM in KB: 512, 1024 or 2048
 *   slow=512                        slow RAM at 0xC00000 in KB: 0, 512, 1024
 *   joykeys=arrows                  keyboard joystick in port 2: off, arrows
 *                                   (Right Ctrl/Alt fire), numpad (0 . fire)
 *   meter=on                        performance meter (EMU ms, FPS) shown
 *   video=ntsc                      NTSC machine (60 Hz, 263 lines); default pal
 *   display=480                     PAL on 640x480 (240 rows shown) for displays
 *                                   that refuse 640x512
 *   floppy=real                     disks turn at their real speed (2 us a bit,
 *                                   ~0.4 s a track); default turbo: as fast as
 *                                   disk DMA asks
 * Uploads go over the link (link_proto.h LINK_OP_UPLOAD_*) with the stream
 * paused; BOOT then makes the slave restart from them.
 */
#include "media.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "ff.h"
#include "frank/storage.h"

#include "amiga_link.h"
#include "link_stream.h"
#include "stream.h"
#include "usb_amiga.h"
#include "scp.h"

#define INI_PATH "0:/amiga/frank-amiga.ini"

static link_session_t *sess;
static FATFS fs;
static bool mounted;
static uint8_t buf[LINK_UPLOAD_CHUNK] __attribute__((aligned(4)));
static bool paused;              /* media_pause(): the slave is frozen already */
static bool in_menu, booted_in_menu;

media_config_t media_config;

bool media_mount(void) {
    if (mounted) return true;
    return media_remount();
}

/* A fresh mount (the card may have been swapped: FatFs keeps the old one's
 * FAT and directories). Callers retry once with it when an open fails. */
bool media_remount(void) {
    mounted = false;
    f_unmount("0:");
    FRESULT r = frank_sd_mount();        /* frank-sdk: SDIO (SPI fall-back) */
    if (r != FR_OK) { printf("media: no microSD (%d)\n", r); return false; }
    mounted = true;
    return true;
}

/* Bitwise CRC-32 (IEEE), resumable: same result as link_crc32(). */
static uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n) {
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1u));
    }
    return ~crc;
}

static bool ctrl(uint16_t op, uint32_t a0, uint32_t a1) {
    return link_m_send_ctrl(sess, op, a0, a1, NULL, 0) && link_m_recv_ctrl(sess) &&
           link_rx_hdr(sess)->op == (uint16_t)(op | 1u);
}

/* Flux images in DF0/DF1: their tracks go to the slave as it asks. */
static scp_t scp[2];
static uint16_t track_len[2][SCP_TRACKS];   /* decoded and cached (0: not yet) */
static int bg_next[2];                      /* where the background decoding goes on */
static uint8_t bg_failed[2][SCP_TRACKS / 8];  /* tracks it could not read */

static void cache_reset(int d) {
    memset(track_len[d], 0, sizeof track_len[d]);
    memset(bg_failed[d], 0, sizeof bg_failed[d]);
    bg_next[d] = 0;
}

/* Images whose tracks the master builds as the slave's drive asks: .scp
 * flux and .ipf (scp.c, ipf.c). */
static bool is_scp(const char *path) {
    const size_t n = strlen(path);
    return n > 4 && (!strcasecmp(path + n - 4, ".scp") || !strcasecmp(path + n - 4, ".ipf"));
}

/* An .ipf's track index, per drive (master PSRAM, free 0x120000..0x16FFFF). */
#define IPF_INDEX(d) ((ipf_t *)(0x11000000u + 0x120000u + (uint32_t)(d) * 0x8000u))

bool media_upload(uint32_t target, const char *path) {
    if (!media_mount()) return false;

    /* A running slave first parks its emulation at a frame boundary (up to
     * a frame) before it answers; the stream's 20 ms is too tight. */
    const uint32_t saved_timeout = sess->handshake_timeout_us;
    sess->handshake_timeout_us = 200000;
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK &&
        (!media_remount() || f_open(&f, path, FA_READ) != FR_OK)) {
        printf("media: cannot open %s\n", path);
        return false;
    }
    const uint32_t size = (uint32_t)f_size(&f);
    if (!ctrl(LINK_OP_UPLOAD_BEGIN, target, size) || !link_rx_hdr(sess)->arg0) {
        printf("media: slave refused %s (%lu bytes)\n", path, (unsigned long)size);
        f_close(&f);
        sess->handshake_timeout_us = saved_timeout;
        return false;
    }
    uint32_t crc = 0, off = 0;
    const uint64_t t0 = time_us_64();
    bool ok = true;
    while (ok && off < size) {
        UINT got = 0;
        const uint32_t want = size - off < sizeof buf ? size - off : sizeof buf;
        ok = f_read(&f, buf, want, &got) == FR_OK && got == want;
        if (!ok) break;
        crc = crc32_update(crc, buf, got);
        const uint32_t n = (got + 3u) & ~3u;          /* whole words */
        for (uint32_t i = got; i < n; i++) buf[i] = 0;
        ok = link_m_send_ctrl(sess, LINK_OP_UPLOAD_CHUNK, off, n, NULL, 0) &&
             link_m_bulk_send(sess, buf, n) && link_m_recv_ctrl(sess) &&
             link_rx_hdr(sess)->op == (LINK_OP_UPLOAD_CHUNK | 1u) &&
             link_rx_hdr(sess)->arg0;
        off += got;
    }
    f_close(&f);
    ok = ok && ctrl(LINK_OP_UPLOAD_END, crc, 0) && link_rx_hdr(sess)->arg1;
    printf("media: %s -> slave (%lu bytes, crc %08lx) %s in %lu ms\n", path,
           (unsigned long)size, (unsigned long)crc, ok ? "ok" : "FAILED",
           (unsigned long)((time_us_64() - t0) / 1000u));
    sess->handshake_timeout_us = saved_timeout;
    return ok;
}

static void trim(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = 0;
}

static void prefix_path(char *dst, size_t cap, const char *v) {
    snprintf(dst, cap, "%s%s", v[0] == '0' && v[1] == ':' ? "" : "0:", v);
}

bool media_load_config(void) {
    memset(&media_config, 0, sizeof media_config);
    media_config.chip_kb = 512;
    media_config.slow_kb = 512;
    if (!media_mount()) return false;
    FIL f;
    if (f_open(&f, INI_PATH, FA_READ) != FR_OK &&
        (!media_remount() || f_open(&f, INI_PATH, FA_READ) != FR_OK)) {
        printf("media: no %s\n", INI_PATH);
        return false;
    }
    char line[300];
    while (f_gets(line, sizeof line, &f)) {
        trim(line);
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#' || line[0] == ';') continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "kick")) prefix_path(media_config.kick, sizeof media_config.kick, v);
        else if (!strcmp(k, "ext")) prefix_path(media_config.ext, sizeof media_config.ext, v);
        else if (!strcmp(k, "df0")) prefix_path(media_config.df0, sizeof media_config.df0, v);
        else if (!strcmp(k, "df1")) prefix_path(media_config.df1, sizeof media_config.df1, v);
        else if (!strcmp(k, "hdf")) prefix_path(media_config.hdf, sizeof media_config.hdf, v);
        else if (!strcmp(k, "drives")) media_config.drive1 = atoi(v) >= 2;
        else if (!strcmp(k, "chip")) media_config.chip_kb = (uint16_t)atoi(v);
        else if (!strcmp(k, "slow")) media_config.slow_kb = (uint16_t)atoi(v);
        else if (!strcmp(k, "joykeys")) media_config.joykeys = usb_amiga_joykeys_parse(v);
        else if (!strcmp(k, "meter")) media_config.meter = !strcmp(v, "on") || !strcmp(v, "1");
        else if (!strcmp(k, "video")) media_config.ntsc = !strcasecmp(v, "ntsc");
        else if (!strcmp(k, "display")) media_config.display480 = atoi(v) == 480;
        else if (!strcmp(k, "floppy")) media_config.floppy_real = !strcasecmp(v, "real");
        else if (!strcmp(k, "machine")) media_config.a1200 = !strcasecmp(v, "a1200");
    }
    f_close(&f);
    if (media_config.df1[0]) media_config.drive1 = true;
    printf("media: %s kick=%s ext=%s df0=%s df1=%s%s, %u KB chip + %u KB slow\n",
           media_config.a1200 ? "A1200" : "A500", media_config.kick,
           media_config.ext, media_config.df0, media_config.df1,
           media_config.drive1 ? "" : " (no DF1)", media_config.chip_kb, media_config.slow_kb);
    return media_config.kick[0] != 0;
}

/* Writes media_config back to the ini (paths without the "0:" drive), so
 * a Kickstart or disk chosen in the file manager is there after power-off. */
bool media_save_ini(void) {
    if (!media_mount()) return false;
    FIL f;
    if (f_open(&f, INI_PATH, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
#define NO_DRIVE(p) ((p)[0] == '0' && (p)[1] == ':' ? (p) + 2 : (p))
    f_printf(&f, "# frank-amiga: Kickstart and disks at power-on (see master/src/media.c)\n");
    if (media_config.kick[0]) f_printf(&f, "kick=%s\n", NO_DRIVE(media_config.kick));
    if (media_config.ext[0]) f_printf(&f, "ext=%s\n", NO_DRIVE(media_config.ext));
    if (media_config.df0[0]) f_printf(&f, "df0=%s\n", NO_DRIVE(media_config.df0));
    if (media_config.df1[0]) f_printf(&f, "df1=%s\n", NO_DRIVE(media_config.df1));
    else if (media_config.drive1) f_printf(&f, "drives=2\n");
    if (media_config.hdf[0]) f_printf(&f, "hdf=%s\n", NO_DRIVE(media_config.hdf));
#undef NO_DRIVE
    f_printf(&f, "chip=%u\nslow=%u\n", media_config.chip_kb, media_config.slow_kb);
    f_printf(&f, "joykeys=%s\n", usb_amiga_joykeys_name(media_config.joykeys));
    if (media_config.meter) f_printf(&f, "meter=on\n");
    if (media_config.ntsc) f_printf(&f, "video=ntsc\n");
    if (media_config.display480) f_printf(&f, "display=480\n");
    if (media_config.floppy_real) f_printf(&f, "floppy=real\n");
    if (media_config.a1200) f_printf(&f, "machine=a1200\n");
    const bool ok = f_close(&f) == FR_OK;
    printf("media: %s %s\n", INI_PATH, ok ? "saved" : "NOT saved");
    return ok;
}

/* ── The IDE drive's hard-disk image ───────────────────────────────────── */
/* Its FatFs file (with a sector buffer) in master PSRAM, free 0x140000 on:
 * SRAM is full. */
#define hdf_file (*(FIL *)(0x11000000u + 0x140000u))
static bool hdf_is_open, hdf_dirty;
static uint64_t hdf_dirty_since;
volatile uint32_t media_hdf_reads, media_hdf_writes;

/* Opens media_config.hdf; its 512-byte sectors (0: none). */
static uint32_t hdf_open(void) {
    if (hdf_is_open) { f_close(&hdf_file); hdf_is_open = false; }
    hdf_dirty = false;
    if (!media_config.hdf[0] || !media_mount()) return 0;
    if (f_open(&hdf_file, media_config.hdf, FA_READ | FA_WRITE) != FR_OK &&
        (!media_remount() || f_open(&hdf_file, media_config.hdf, FA_READ | FA_WRITE) != FR_OK)) {
        printf("media: hard disk %s not found\n", media_config.hdf);
        return 0;
    }
    hdf_is_open = true;
    const uint32_t sectors = (uint32_t)(f_size(&hdf_file) / 512u);
    printf("media: hard disk %s, %lu sectors (%lu KB)\n", media_config.hdf,
           (unsigned long)sectors, (unsigned long)(sectors / 2u));
    return sectors;
}

/* The slave's IDE drive wants blocks, or has written sectors. */
static void serve_hdf(void) {
    for (int guard = 0; guard < 16; guard++) {
        if (!ctrl(LINK_OP_HDFREQ, 0, 0)) break;
        const uint32_t kind = link_rx_hdr(sess)->arg0, arg = link_rx_hdr(sess)->arg1;
        if (kind == 2) {
            if (!link_m_bulk_recv(sess, buf, 512u)) break;
            UINT n = 0;
            if (!hdf_is_open || f_lseek(&hdf_file, (FSIZE_t)arg * 512u) != FR_OK ||
                f_write(&hdf_file, buf, 512u, &n) != FR_OK || n != 512u)
                printf("media: hard disk sector %lu not written\n", (unsigned long)arg);
            media_hdf_writes++;
            hdf_dirty = true;
            hdf_dirty_since = time_us_64();
            continue;
        }
        if (kind != 1 || !hdf_is_open) break;
        UINT n = 0;
        if (f_lseek(&hdf_file, (FSIZE_t)arg * LINK_HDF_BLOCK) != FR_OK ||
            f_read(&hdf_file, buf, LINK_HDF_BLOCK, &n) != FR_OK)
            n = 0;
        memset(buf + n, 0, LINK_HDF_BLOCK - n);   /* past the end: zeros */
        media_hdf_reads++;
        const bool ok = link_m_send_ctrl(sess, LINK_OP_HDFDATA, arg, LINK_HDF_BLOCK, NULL, 0) &&
                        link_m_bulk_send(sess, buf, LINK_HDF_BLOCK) && link_m_recv_ctrl(sess) &&
                        link_rx_hdr(sess)->op == (LINK_OP_HDFDATA | 1u) && link_rx_hdr(sess)->arg0;
        if (!ok) {
            printf("media: hard disk block %lu not delivered\n", (unsigned long)arg);
            break;
        }
    }
}

bool media_set_hdf(const char *path) {
    if (!strcmp(path, "none")) media_config.hdf[0] = 0;
    else prefix_path(media_config.hdf, sizeof media_config.hdf, path);
    media_save_ini();
    return media_boot();
}

bool media_boot(void) {
    if (!media_config.kick[0]) return false;
    paused = false;                  /* a fresh slave is not frozen */
    if (in_menu) booted_in_menu = true;
    stream_stop();
    bool ok = media_upload(LINK_UP_ROM, media_config.kick);
    if (ok && media_config.ext[0]) ok = media_upload(LINK_UP_EXT, media_config.ext);
    uint32_t flags = media_config.drive1 ? LINK_BOOT_DF1 : 0;
    uint32_t chip = media_config.chip_kb >= 2048 ? 2u : media_config.chip_kb >= 1024 ? 1u : 0u;
    uint32_t slow = media_config.slow_kb == 0 ? 1u : media_config.slow_kb >= 1024 ? 2u : 0u;
    if (media_config.a1200) {
        /* Alice's 2 MB of chip RAM and no slow RAM (its PSRAM is the
         * A1200's Fast RAM, see the slave's MemoryBoot.c). */
        flags |= LINK_BOOT_A1200;
        chip = 2u;
        slow = 1u;
    }
    flags |= chip << LINK_BOOT_CHIP_SHIFT | slow << LINK_BOOT_SLOW_SHIFT;
    if (media_config.ntsc) flags |= LINK_BOOT_NTSC;
    else if (!media_config.display480) flags |= LINK_BOOT_ROWS256;
    if (media_config.floppy_real) flags |= LINK_BOOT_FLOPPY_REAL;
    /* The IDE drive's image stays on the card (served as the slave asks,
     * serve_hdf()); its cache takes DF1's image area on the slave. */
    const uint32_t hdf_sectors = hdf_open();
    for (int d = 0; d < 2 && ok; d++) {
        const char *path = d ? media_config.df1 : media_config.df0;
        scp_close(&scp[d]);
        cache_reset(d);
        if (!path[0]) continue;
        if (d && hdf_sectors && !is_scp(path)) {
            printf("media: DF1 image left out: the hard disk's cache uses its memory\n");
            continue;
        }
        if (is_scp(path)) {
            if (scp_open(&scp[d], path, IPF_INDEX(d)) || (media_remount() && scp_open(&scp[d], path, IPF_INDEX(d))))
                flags |= d ? LINK_BOOT_DF1_EXT : LINK_BOOT_DF0_EXT;
        } else if (media_upload(d ? LINK_UP_DF1 : LINK_UP_DF0, path)) {
            flags |= d ? LINK_BOOT_DF1_DISK : LINK_BOOT_DF0_DISK;
        }
    }
    if (ok) ok = ctrl(LINK_OP_BOOT, flags, hdf_sectors);
    printf("media: boot %s\n", ok ? "sent" : "FAILED");
    return ok;
}

bool media_insert(int drive, const char *path) {
    char *dst = drive ? media_config.df1 : media_config.df0;
    if (strcmp(path, "none") && is_scp(path)) {
        char p[256];
        prefix_path(p, sizeof p, path);
        cache_reset(drive);
        if (!scp_open(&scp[drive], p, IPF_INDEX(drive)) && !(media_remount() && scp_open(&scp[drive], p, IPF_INDEX(drive)))) {
            printf("media: %s is not an SCP/IPF image\n", p);
            return false;
        }
        stream_stop();
        const bool ok = ctrl(LINK_OP_INSERT, (uint32_t)drive, 2);
        stream_start();
        printf("media: DF%d flux image %s %s\n", drive, p, ok ? "inserted" : "FAILED");
        if (ok) {
            snprintf(dst, sizeof media_config.df0, "%s", p);
            if (drive) media_config.drive1 = true;
        }
        return ok;
    }
    scp_close(&scp[drive]);
    if (!strcmp(path, "none")) {             /* eject */
        stream_stop();
        const bool ok = ctrl(LINK_OP_INSERT, (uint32_t)drive, 0);
        stream_start();
        if (ok) dst[0] = 0;
        return ok;
    }
    char p[256];
    prefix_path(p, sizeof p, path);
    stream_stop();
    const bool ok = media_upload(drive ? LINK_UP_DF1 : LINK_UP_DF0, p) &&
                    ctrl(LINK_OP_INSERT, (uint32_t)drive, 1);
    stream_start();
    if (ok) {
        snprintf(dst, sizeof media_config.df0, "%s", p);
        if (drive) media_config.drive1 = true;
    }
    return ok;
}

/* Disk write-back: the tracks the slave wrote go into the ADF files. */
static bool save_drive(int drive) {
    const char *path = drive ? media_config.df1 : media_config.df0;
    if (!ctrl(LINK_OP_DIRTY, (uint32_t)drive, 0)) return false;
    /* A disk decoded from a flux image keeps its writes in memory only. */
    if (is_scp(path)) path = "";
    const uint32_t tracks = link_rx_hdr(sess)->arg0;
    if (!tracks) return true;
    uint8_t map[LINK_DISK_TRACKS / 8];
    memcpy(map, (const uint8_t *)link_rx_hdr(sess) + sizeof(link_hdr_t), sizeof map);
    FIL f;
    const bool open = path[0] && media_mount() &&
        (f_open(&f, path, FA_WRITE) == FR_OK ||
         (media_remount() && f_open(&f, path, FA_WRITE) == FR_OK));
    uint32_t saved = 0;
    for (uint32_t t = 0; t < LINK_DISK_TRACKS; t++) {
        if (!(map[t >> 3] & (1u << (t & 7)))) continue;
        if (!ctrl(LINK_OP_DOWNLOAD, drive ? LINK_UP_DF1 : LINK_UP_DF0, t) ||
            !link_rx_hdr(sess)->arg0 || !link_m_bulk_recv(sess, buf, LINK_TRACK_BYTES))
            break;
        UINT n = 0;
        if (open && f_lseek(&f, t * LINK_TRACK_BYTES) == FR_OK &&
            f_write(&f, buf, LINK_TRACK_BYTES, &n) == FR_OK && n == LINK_TRACK_BYTES)
            saved++;
    }
    if (open) f_close(&f);
    printf("media: DF%d %lu of %lu written tracks saved to %s\n", drive, (unsigned long)saved,
           (unsigned long)tracks, path[0] ? path : "(no file)");
    return saved == tracks;
}

bool media_state(bool load) {
    return ctrl(LINK_OP_STATE, load ? 1u : 0u, 0);
}

/* Savestates on the SD card (link_proto.h STATE*): the slave freezes at a
 * frame end; its emulator ranges and RAM go to or come from `path`
 * (ranges first: they hold the RAM banks' places). A state belongs to the
 * slave firmware and machine that made it; a load refuses anything else. */
#define STATE_FILE_MAGIC 0x46415331u    /* "FAS1" */
static bool state_info(link_state_info_t *i) {
    if (!ctrl(LINK_OP_STATEINFO, 0, 0)) return false;
    memcpy(i, (const uint8_t *)link_rx_hdr(sess) + sizeof(link_hdr_t), sizeof *i);
    return i->magic == LINK_STATE_MAGIC;
}

static bool state_freeze(link_state_info_t *i) {
    if (paused) return state_info(i) && i->frozen;
    if (!ctrl(LINK_OP_STATE, 2, 0)) return false;
    for (int t = 0; t < 2000; t++) {            /* up to 10 s */
        if (state_info(i) && i->frozen) {
            if (t > 20) printf("state: stopped after %d ms\n", t * 5);
            return true;
        }
        sleep_ms(5);
    }
    return false;
}

bool media_state_file(bool load, const char *path) {
    char p[256];
    prefix_path(p, sizeof p, path);
    if (!media_mount()) return false;
    FIL f;
    if (f_open(&f, p, load ? FA_READ : FA_WRITE | FA_CREATE_ALWAYS) != FR_OK &&
        (!media_remount() ||
         f_open(&f, p, load ? FA_READ : FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)) {
        printf("state: cannot open %s\n", p);
        return false;
    }
    if (!paused) stream_stop();
    const uint64_t t0 = time_us_64();
    link_state_info_t now, file;
    bool ok = state_freeze(&now);
    if (!ok) printf("state: the slave did not stop\n");
    UINT n = 0;
    if (ok && load) {
        uint32_t magic = 0;
        ok = f_read(&f, &magic, 4, &n) == FR_OK && n == 4 && magic == STATE_FILE_MAGIC &&
             f_read(&f, &file, sizeof file, &n) == FR_OK && n == sizeof file &&
             file.data_start == now.data_start && file.bss_start == now.bss_start &&
             !memcmp(file.len, now.len, sizeof now.len);
        if (!ok) printf("state: %s is not a state of this firmware and machine\n", p);
    } else if (ok) {
        const uint32_t magic = STATE_FILE_MAGIC;
        ok = f_write(&f, &magic, 4, &n) == FR_OK && n == 4 &&
             f_write(&f, &now, sizeof now, &n) == FR_OK && n == sizeof now;
    }
    for (uint32_t r = 0; ok && r < LINK_STATE_REGIONS; r++) {
        for (uint32_t off = 0; ok && off < now.len[r]; ) {
            const uint32_t left = now.len[r] - off;
            const uint32_t chunk = left < sizeof buf ? left : sizeof buf;
            const uint32_t a0 = r << 28 | off;
            if (load) {
                ok = f_read(&f, buf, chunk, &n) == FR_OK && n == chunk &&
                     link_m_send_ctrl(sess, LINK_OP_STATEWRITE, a0, chunk, NULL, 0) &&
                     link_m_bulk_send(sess, buf, chunk) && link_m_recv_ctrl(sess) &&
                     link_rx_hdr(sess)->op == (LINK_OP_STATEWRITE | 1u) &&
                     link_rx_hdr(sess)->arg0;
            } else {
                ok = ctrl(LINK_OP_STATEREAD, a0, chunk) && link_rx_hdr(sess)->arg0 &&
                     link_m_bulk_recv(sess, buf, chunk) &&
                     f_write(&f, buf, chunk, &n) == FR_OK && n == chunk;
            }
            off += chunk;
        }
    }
    f_close(&f);
    /* A failed load leaves a half-written machine: resume it as restored
     * anyway (the display starts afresh), and say so. */
    /* Paused (a menu): media_resume() thaws, and redraws in any case. */
    const bool thawed = paused || ctrl(LINK_OP_STATE, load ? 4 : 3, 0);
    if (!paused) stream_start();
    uint32_t total = 0;
    for (uint32_t r = 0; r < LINK_STATE_REGIONS; r++) total += now.len[r];
    printf("state: %s %s (%lu KB) %s in %lu ms\n", load ? "loaded from" : "saved to", p,
           (unsigned long)(total >> 10), ok && thawed ? "ok" : "FAILED",
           (unsigned long)((time_us_64() - t0) / 1000u));
    return ok && thawed;
}

/* The menus: the machine stops between two instructions while they are
 * open, and starts again with its display redrawn (thaw "restored"). */
bool media_pause(void) {
    in_menu = true;
    booted_in_menu = false;
    stream_stop();
    link_state_info_t i;
    paused = false;
    paused = state_freeze(&i);
    if (!paused) printf("media: the slave did not stop for the menu\n");
    return paused;
}

void media_resume(void) {
    if (booted_in_menu) sleep_ms(300);   /* the slave restarted: let it come up */
    else ctrl(LINK_OP_STATE, 4, 0);
    paused = false;
    in_menu = booted_in_menu = false;
    stream_start();
}

int media_poke(uint32_t addr, int value) {
    if (!ctrl(LINK_OP_POKE, addr, value < 0 ? LINK_POKE_READ : (uint32_t)value & 0xFFu))
        return -1;
    return (int)(link_rx_hdr(sess)->arg0 & 0xFFu);
}

/* Decoded flux tracks, cached in master PSRAM (16 KB slots, 2.6 MB a
 * drive): revisits are instant. The rest of the disk is decoded in the
 * background, from the last track asked for on, so most requests find
 * their track ready. */
#define TRACK_CACHE(d, t) ((uint8_t *)(0x11000000u + 0x200000u + (uint32_t)(d) * 0x2A0000u + \
                                       (uint32_t)(t) * 0x4000u))

/* A slot: the MFM, then (from 14 KB on) a timed track's cell table. */
#define TRACK_MFM_MAX 0x3800u
#define TRACK_CELLS(d, t) ((uint16_t *)(TRACK_CACHE(d, t) + TRACK_MFM_MAX))
static uint16_t track_ncells[2][SCP_TRACKS], track_spread[2][SCP_TRACKS];
static scp_cells_t cells;

static void track_store(int d, int t, uint32_t n) {
    memcpy(TRACK_CACHE(d, t), buf, n);
    memcpy(TRACK_CELLS(d, t), cells.ns, cells.n * 2u);
    track_ncells[d][t] = cells.n;
    track_spread[d][t] = cells.spread;
    track_len[d][t] = (uint16_t)n;
}

static uint32_t track_get(int d, int t) {
    if (t < 0 || t >= SCP_TRACKS) return 0;
    if (!track_len[d][t]) {
        const uint32_t n = scp_track(&scp[d], t, buf, TRACK_MFM_MAX, &cells);
        if (!n) return 0;
        track_store(d, t, n);
    }
    return track_len[d][t];
}

/* Bench: decode a track into the cache (if it is not there yet); returns
 * its length, and its cell-table entries and spread (1/1000) in `timing`
 * (entries | spread << 16). The track is at master PSRAM 0x200000 + drive *
 * 0x2A0000 + track * 16 KB (uncached view 0x15000000 + that, over SWD), its
 * cell table 14 KB on. */
uint32_t media_flux_dump(int drive, int track, uint32_t *timing) {
    if (drive < 0 || drive > 1 || !scp[drive].open) return 0;
    const uint32_t n = track_get(drive, track);
    *timing = n ? (uint32_t)track_ncells[drive][track] | (uint32_t)track_spread[drive][track] << 16 : 0;
    return n;
}

/* Bench: a track's raw SCP block into master PSRAM 0x7C0000 (256 KB). */
uint32_t media_scp_raw(int drive, int track) {
    if (drive < 0 || drive > 1 || !scp[drive].open) return 0;
    return scp_raw_track(&scp[drive], track, (uint8_t *)(0x11000000u + 0x7C0000u), 0x40000u);
}

/* The slave's flux-image drive wants a track: send it. */
static void serve_tracks(void) {
    for (int guard = 0; guard < 2; guard++) {
        if (!ctrl(LINK_OP_TRACKREQ, 0, 0)) break;
        const uint32_t d = link_rx_hdr(sess)->arg0, t = link_rx_hdr(sess)->arg1;
        if (d > 1 || !scp[d].open) break;
        const uint64_t t0 = time_us_64();
        const uint32_t n = track_get((int)d, (int)t);
        if (!n) break;
        /* The MFM, then a timed track's cells (padded to 4 bytes). */
        const uint32_t nc = track_ncells[d][t], tb = (nc * 2u + 3u) & ~3u;
        memcpy(buf, TRACK_CACHE(d, t), n);
        memcpy(buf + n, TRACK_CELLS(d, t), nc * 2u);
        const bool ok = link_m_send_ctrl(sess, LINK_OP_TRACKDATA, d | t << 8 | nc << 16, n + tb, NULL, 0) &&
                        link_m_bulk_send(sess, buf, n + tb) && link_m_recv_ctrl(sess) &&
                        link_rx_hdr(sess)->op == (LINK_OP_TRACKDATA | 1u) && link_rx_hdr(sess)->arg0;
        if (!ok) {
            printf("media: DF%lu track %lu not delivered\n", (unsigned long)d, (unsigned long)t);
            break;
        }
        const uint32_t ms = (uint32_t)((time_us_64() - t0) / 1000u);
        if (ms > 50u)   /* a decode the background did not hide */
            printf("media: DF%lu track %lu took %lu ms\n", (unsigned long)d, (unsigned long)t,
                   (unsigned long)ms);
        bg_next[d] = (int)t & ~1;   /* go on from this cylinder */
    }
}

/* One background step: a slice of a track's flux from the card (4 KB, a
 * couple of ms), or its decoding at the end. The stream takes one chunk a
 * main-loop pass, so the steps get a third of the time at most. */
static bool bench_hold;     /* sdhold: the bench stages a file over the cache */
void media_bench_hold(void) { bench_hold = true; }

static void prefetch_step(void) {
    static int bg_d = -1;
    if (bench_hold) return;
    static uint64_t next_us;
    const uint64_t now = time_us_64();
    if (now < next_us) return;
    if (bg_d >= 0 && scp[bg_d].bg_track >= 0) {
        const int t = scp[bg_d].bg_track;
        const uint32_t n = scp_bg_step(&scp[bg_d], 4096u, buf, TRACK_MFM_MAX, &cells);
        next_us = time_us_64() + 2u * (time_us_64() - now);
        if (n && !track_len[bg_d][t]) track_store(bg_d, t, n);
        return;
    }
    bg_d = -1;
    for (int d = 0; d < 2; d++) {
        if (!scp[d].open) continue;
        for (int k = 0; k < SCP_TRACKS; k++) {
            const int t = (bg_next[d] + k) % SCP_TRACKS;
            if (!track_len[d][t] && scp[d].offset[t] && !(bg_failed[d][t >> 3] & (1u << (t & 7)))) {
                if (scp_bg_start(&scp[d], t)) bg_d = d;
                else bg_failed[d][t >> 3] |= (uint8_t)(1u << (t & 7));
                bg_next[d] = t;
                return;
            }
        }
    }
}

void media_poll(void) {
    if (stream_hdf_wanted) {
        stream_hdf_wanted = false;
        serve_hdf();
    }
    /* Written sectors reach the card's FAT a second after the last. */
    if (hdf_dirty && time_us_64() - hdf_dirty_since > 1000000u) {
        hdf_dirty = false;
        f_sync(&hdf_file);
    }
    if (stream_track_wanted) {
        stream_track_wanted = false;
        serve_tracks();
    } else {
        prefetch_step();
    }
    /* Save a second after the slave reports writes: a game's save is a
     * burst of tracks, taken in one go between two stream requests. */
    static uint64_t dirty_since;
    if (!stream_disk_dirty) { dirty_since = 0; return; }
    const uint64_t now = time_us_64();
    if (!dirty_since) { dirty_since = now; return; }
    if (now - dirty_since < 1000000u) return;
    stream_disk_dirty = false;
    dirty_since = 0;
    save_drive(0);
    save_drive(1);
}

/* Bench helper: save `size` bytes of master PSRAM at `offset` as a file. */
bool media_sdput(uint32_t offset, uint32_t size, const char *path) {
    memset(track_len, 0, sizeof track_len);   /* the bench area overlaps the track cache */
    if (!media_mount()) return false;
    char p[256];
    prefix_path(p, sizeof p, path);
    /* Create the parent directories. */
    for (char *q = p + 3; (q = strchr(q, '/')); q++) {
        *q = 0;
        f_mkdir(p);
        *q = '/';
    }
    FIL f;
    if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        printf("media: cannot create %s\n", p);
        return false;
    }
    /* Uncached alias: the bench writes this area over SWD. */
    const uint8_t *src = (const uint8_t *)(0x15000000u + offset);
    UINT put = 0;
    const bool ok = f_write(&f, src, size, &put) == FR_OK && put == size;
    f_close(&f);
    printf("media: wrote %lu bytes to %s, crc %08lx %s\n", (unsigned long)size, p,
           (unsigned long)crc32_update(0, src, size), ok ? "ok" : "FAILED");
    bench_hold = false;
    return ok;
}

void media_init(link_session_t *s) { sess = s; }

void media_set_floppy(bool real) {
    media_config.floppy_real = real;
    stream_input(LINK_EV_FLOPPY, real ? 1u : 0u, 0, 0);
    const bool saved = media_save_ini();
    printf("media: floppy=%s %s\n", real ? "real" : "turbo", saved ? "saved" : "NOT saved");
}

/* PAL or NTSC: the display's rate is fixed from boot, so a change is saved
 * to the ini and the board restarts (the master's reset restarts the
 * slave too). */
void media_set_standard(bool ntsc) {
    if (ntsc == media_config.ntsc) return;
    media_config.ntsc = ntsc;
    const bool saved = media_save_ini();
    printf("media: video=%s %s, restarting\n", ntsc ? "ntsc" : "pal",
           saved ? "saved" : "NOT saved");
    sleep_ms(200);
    watchdog_reboot(0, 0, 0);
}
