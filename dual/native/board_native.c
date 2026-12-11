// frank-amiga — native board pipeline (BOARD=1 native/build.sh).
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Runs the board's display path on the desktop: the chipset's events go
// through the slave's host_link.c into its message ring, the messages are
// copied into the master's ring as the link would (whole, in order), and
// the master's Denise (denise_c1.c) renders them into its indexed frames,
// which denise_frames.c expands to RGB888 row by row as the HDMI scanout
// does. The pictures are the board's, bit for bit, without the board.
// Replaces host_native.c (the ARGB raster path) in this build.

#include "pico_stub.h"
#include "Host.h"
#include "host_link.h"
#include "denise/denise.h"
#include "denise/denise_frames.h"
#include "video/hstx_video.h"
#include "osd.h"
#include "../omega/DisplayLayout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void denise_c1_poll(void);

native_timer_hw_t native_timer_hw;
volatile uint32_t host_emu_tenths_ms;
unsigned long native_frame_counter;   // emulated frames (VBLs)

// ── Master-side stubs ─────────────────────────────────────────────────────
uint8_t video_nibble_to_8(uint32_t nibble) { return (uint8_t)(nibble * 17u); }
uint32_t video_width(void) { return 640; }
uint32_t video_rows(void) { return OMEGA_DIRECT_ROWS; }
static bool weave;
void video_set_weave(bool on) { weave = on; }
void osd_meter_frame(uint32_t emu_tenths_ms) { (void)emu_tenths_ms; }
void osd_overlay_row(uint32_t row, uint32_t *rgb888, uint32_t width) {
    (void)row; (void)rgb888; (void)width;
}
void denise_audio_service(void) {}
volatile uint32_t denise_corrupt_count;
void denise_stream_corrupt(uint32_t header) {
    if (denise_corrupt_count++ < 10)
        fprintf(stderr, "board: corrupt stream, header %08x\n", header);
}

// ── Scanout ───────────────────────────────────────────────────────────────
#define OUT_W 640
#define OUT_H OMEGA_DIRECT_ROWS
static uint32_t out[2 * OUT_H][OUT_W];   // line-doubled, or woven fields
static unsigned long frames_shown;

void native_frame_published(void) {
    denise_frame_start(0);
    for (uint32_t y = 0; y < OUT_H; ++y) {
        if (weave) {
            denise_row(y, 0, out[2 * y], OUT_W);
            denise_row(y, 1, out[2 * y + 1], OUT_W);
        } else {
            denise_row(y, 2, out[2 * y], OUT_W);
            memcpy(out[2 * y + 1], out[2 * y], sizeof out[0]);
        }
    }
    frames_shown++;
}

// ── The link: slave ring -> master ring ───────────────────────────────────
void native_board_pump(void) {
    static bool ready;
    if (!ready) {
        ready = true;
        denise_frames_init(calloc(4, sizeof(dvi_indexed_frame_t)));
        denise_c1_init();
    }
    for (;;) {
        const bool more = host_events_drain();
        uint32_t slot, n = host_ring_pending(&slot);
        if (!n && !more)
            break;
        const uint32_t words = host_ring_words();
        const uint32_t *ring = host_ring_base();
        while (n) {
            uint32_t k = words - slot < n ? words - slot : n;
            const uint32_t room = denise_ring_space();
            if (k > room)
                k = room;
            if (!k) {
                denise_c1_poll();
                continue;
            }
            denise_ring_put(&ring[slot], k);
            host_ring_consume(k);
            slot = (slot + k) % words;
            n -= k;
        }
        denise_c1_poll();
        // The stream requests carry the master's oldest buffered frame
        // (unchanged rows then go as MSG_ROW_SAME).
        host_master_oldest(denise_oldest_frame & 0xFFFFFFu);
    }
}

// Once per emulated frame (host_link.c hostDisplay()).
void host_frame_paced(void) {
    native_frame_counter++;
    native_board_pump();
}

// ── main_native.c's hooks ─────────────────────────────────────────────────
void native_dump_ppm(const char *path) {
    native_board_pump();
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fprintf(f, "P6\n%d %d\n255\n", OUT_W, 2 * OUT_H);
    for (int y = 0; y < 2 * OUT_H; ++y)
        for (int x = 0; x < OUT_W; ++x) {
            const uint32_t p = out[y][x];
            const unsigned char rgb[3] = { (unsigned char)(p >> 16),
                                           (unsigned char)(p >> 8),
                                           (unsigned char)p };
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

unsigned long native_nonblack_pixels(void) {
    unsigned long n = 0;
    for (int y = 0; y < OUT_H; ++y)
        for (int x = 0; x < OUT_W; ++x)
            n += (out[2 * y][x] & 0xFFFFFFu) != 0;
    return n;
}
