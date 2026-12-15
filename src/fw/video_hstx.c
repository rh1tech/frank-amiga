// DVI/HDMI output through the RP2350 HSTX serializer and its TMDS encoder.
//
// Mode: Video > Output > Mode (video_modes.c; 720x576 @ 50.06 Hz from a 25.2 MHz pixel
// clock, 832 x 605, by default - pico-speccy's hw-proven 576-line timing).  The
// 288 framebuffer rows (amiga.h) become 720x576: each FB row feeds two output
// lines (two different ones for an interlaced row), and each FIFO word carries
// two output pixels that the expander shifts out in turn (a doubled lowres
// pixel or a hires pair).  A larger mode (800x600) frames that in black, which
// the line buffers keep at their ends; a smaller one (640x480) shows a window.
//
// Colours are the Amiga's 12-bit 0x0RGB (direct, or via the row palette).  The TMDS lanes take
// their top four bits straight from those nibbles (NBITS = 3), so colour
// conversion costs nothing; the price is a 240/255 peak level.
//
// Scanout runs entirely from a DMA ping-pong on core 1 with one IRQ per
// transfer, after the pico-examples "dvi_out_hstx_encoder" design (BSD-3,
// Raspberry Pi).  The pin/lane map is pico-speccy's (src/drivers/hdmi/
// hdmi_word.h) for its HDMI_BASE_PIN 12 boards.
#include "video.h"
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/structs/hstx_ctrl.h"
#include "hardware/structs/hstx_fifo.h"
#include "amiga.h"
#include "hdmi_audio.h"

#include "board_pins.h"

// ---- timing (video_timing(), fixed while the scanout runs) ------------------------
static uint32_t H_FP, H_SYNC, H_BP, H_ACTIVE;
static uint32_t V_FP, V_SYNC, V_ACTIVE, V_TOTAL;
static uint32_t pace_lines;          // output lines per emulated frame (hdmi_frame_lines)

#define TMDS_CTRL_00 0x354u
#define TMDS_CTRL_01 0x0abu
#define TMDS_CTRL_10 0x154u
#define TMDS_CTRL_11 0x2abu
#define SYNC_V0_H0 (TMDS_CTRL_00 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V0_H1 (TMDS_CTRL_01 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V1_H0 (TMDS_CTRL_10 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V1_H1 (TMDS_CTRL_11 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))

#define HSTX_CMD_RAW        (0x0u << 12)
#define HSTX_CMD_TMDS       (0x2u << 12)

static const uint32_t sync_word[4] = { SYNC_V0_H0, SYNC_V0_H1, SYNC_V1_H0, SYNC_V1_H1 };   // [vs << 1 | hs]

// ---- state ------------------------------------------------------------------------
#define DMACH_PING 0
#define DMACH_PONG 1

static const amiga_row_t *fb;
// Two pixels a word, the widest mode's line (800); the black either side of a
// framebuffer row is never written.
#define LINE_WORDS 400
// linebuf[row & 1] a row's; [2] the second line of an interlaced row, whose
// first is still going out of [row & 1] while it is expanded
static uint32_t linebuf[3][LINE_WORDS];
static int last_row = -1;          // the row linebuf[last_row & 1] holds
static uint32_t *next_px;          // the buffer the line being prepared goes out of
static uint32_t black_line[LINE_WORDS];         // a picture line outside the window (SRAM: DMA)
// Command lists, by line parity: the one for line L is written while line L-1
// plays from the other.  Every control period is a RAW run, one word per pixel
// (pico-speccy's hdmi_tl_raw_run): no RAW_REPEAT / TMDS_REPEAT, see build_cmd.
// Longest: a blank line of the widest h_total (800x600 framed: 1600) + 4 commands.
#define CMD_WORDS (1600 + 4)
static uint32_t cmdbuf[2][CMD_WORDS];
static volatile uint32_t frames;
static volatile uint32_t lines;              // v_line advances (v_line = lines + 2)
static bool     dma_pong;
static uint32_t v_line;              // next output line to post
static bool     cmd_posted;

// One output line of a row (amiga.h formats) as FIFO words, two output pixels
// each: p | p << 16 doubles a lowres pixel, two indices give a hires pair.  The
// window's columns from its col.
static void __not_in_flash_func(expand_line)(uint32_t *dst, const amiga_row_t *row, int sub,
                                             int col, int cols) {
    switch (row->mode) {
    case AMIGA_ROW_IDX8: {
        const uint8_t *ix = row->px.idx + 2 * col;
        const uint16_t *pal = row->pal;
        for (int x = 0; x < cols; x++)
            dst[x] = pal[ix[2 * x] & 63] | ((uint32_t)pal[ix[2 * x + 1] & 63] << 16);
        break;
    }
    case AMIGA_ROW_LACE4: {
        const uint8_t *n = row->px.nib[sub] + col;
        const uint16_t *pal = row->pal + 16 * sub;
        for (int x = 0; x < cols; x++)
            dst[x] = pal[n[x] >> 4] | ((uint32_t)pal[n[x] & 15] << 16);
        break;
    }
    default: {
        const uint16_t *src = row->px.rgb + col;
        for (int x = 0; x < cols; x += 4) {
            uint32_t a = src[x], b = src[x + 1], c = src[x + 2], d = src[x + 3];
            dst[x]     = a | (a << 16);
            dst[x + 1] = b | (b << 16);
            dst[x + 2] = c | (c << 16);
            dst[x + 3] = d | (d << 16);
        }
        break;
    }
    }
}

// The CRT look (video_set_crt, frank-nes's): the second output line of a
// row a darker copy of the first (a scanline), and with the grille the
// output columns tinted red, green, blue in turn (each keeps its primary,
// the other two at 3/4). On the expanded words - two 0x0RGB pixels each -
// with shifts and masks, no tables: the dark line is f/8 of the bright one,
// f = 4a + 2b + c, as (w >> 1 & a) + (w >> 2 & b) + (w >> 3 & c). Not on an
// interlaced row (the menus', the Amiga's interlace): its lines differ.
static uint32_t crt_m1, crt_m2, crt_m3;      // the dark line's masks (0: that term off)
static volatile bool crt_dark, crt_grille;
static const uint32_t grille_mask[3] = {      // what >> 2 takes off, by word % 3
    // pixels 6k .. 6k+5 tinted R G B R G B, a word two of them (the left one
    // low); a tint takes a quarter off its other two channels
    0x03030033u,   // R | G
    0x00330330u,   // B | R
    0x03300303u,   // G | B
};

void video_set_crt(int mode, int strength) {
    if (strength < 0) strength = 0;
    if (strength > 10) strength = 10;
    // frank-nes's 1 - 0.07 a step, in eighths: 8 (none) .. 2
    int f = (8 * (100 - 7 * strength) + 50) / 100;
    if (f < 2) f = 2;
    if (mode == 0 || f >= 8) { crt_dark = false; crt_grille = mode == 2; return; }
    crt_m1 = f & 4 ? 0x07770777u : 0;
    crt_m2 = f & 2 ? 0x03330333u : 0;
    crt_m3 = f & 1 ? 0x01110111u : 0;
    crt_grille = mode == 2;
    crt_dark = true;
}

static void __not_in_flash_func(crt_dark_copy)(uint32_t *d, const uint32_t *s, int n) {
    const uint32_t m1 = crt_m1, m2 = crt_m2, m3 = crt_m3;
    for (int x = 0; x < n; x++) {
        const uint32_t w = s[x];
        d[x] = (w >> 1 & m1) + (w >> 2 & m2) + (w >> 3 & m3);
    }
}

static void __not_in_flash_func(crt_tint)(uint32_t *d, int n) {
    int x = 0;
    for (; x + 3 <= n; x += 3) {
        d[x] -= d[x] >> 2 & grille_mask[0];
        d[x + 1] -= d[x + 1] >> 2 & grille_mask[1];
        d[x + 2] -= d[x + 2] >> 2 & grille_mask[2];
    }
    for (int k = 0; x < n; x++, k++) d[x] -= d[x] >> 2 & grille_mask[k];
}

// The framebuffer row output line `l` shows (sub = its upper / lower line), or
// -1: a black line, or not a picture line at all.
static inline int __not_in_flash_func(fb_out)(uint32_t l, int *sub) {
    if (l < V_TOTAL - V_ACTIVE) return -1;
    const video_window_t *w = video_window();
    const int out = (int)(l - (V_TOTAL - V_ACTIVE)) - w->y;
    if (out < 0 || out >= 2 * w->rows) return -1;
    *sub = out & 1;
    return w->row + (out >> 1);
}

// `n` pixels of one control word as a RAW block, one word per pixel.
static inline uint32_t *__not_in_flash_func(raw_run)(uint32_t *p, uint32_t n, uint32_t word) {
    *p++ = HSTX_CMD_RAW | n;
    for (uint32_t i = 0; i < n; i++) *p++ = word;
    return p;
}

// The command list of line `l`: sync, its data island and, on an active line,
// the video preamble/guard band and the TMDS command for its pixels (which the
// next transfer carries: the row's, or black_line).  No *_REPEAT commands: with
// RAW_REPEAT | 688 for a blank line's back porch + width, the blank lines took
// ~300 px instead of 800 (hw 2026-10-29, PCp2: 63 Hz, no picture), and split
// into runs of 255 the stream fell apart altogether.  pico-speccy, which works on
// the same boards, paces its blank lines word per pixel.
static uint32_t __not_in_flash_func(build_cmd)(uint32_t *d, uint32_t l) {
    const bool active = l >= V_TOTAL - V_ACTIVE;
    const bool vsync = l >= V_FP && l < V_FP + V_SYNC;
    const uint32_t vs = vsync ? 0u : 1u;
    uint32_t *p = d;
    p = raw_run(p, H_FP, sync_word[vs << 1 | 1]);
#if !AMIGA_DVI
    if (!video_plain_dvi) {
        *p++ = HSTX_CMD_RAW | HDMI_ISLAND_PX;
        hdmi_audio_island(p, active ? 0 : l + 1, vsync); p += HDMI_ISLAND_PX;
        p = raw_run(p, H_SYNC - HDMI_ISLAND_PX, sync_word[vs << 1]);
        if (active) {
            p = raw_run(p, H_BP - HDMI_VLEAD_PX, SYNC_V1_H1);
            *p++ = HSTX_CMD_RAW | HDMI_VLEAD_PX;
            for (int i = 0; i < HDMI_VLEAD_PX; i++) *p++ = hdmi_video_lead[i];
            *p++ = HSTX_CMD_TMDS | H_ACTIVE;
        } else {
            p = raw_run(p, H_BP + H_ACTIVE, sync_word[vs << 1 | 1]);
        }
        return (uint32_t)(p - d);
    }
#endif
    // DVI (the DVI build, or plain DVI asked for at run time: video_plain_dvi):
    // control periods only around the pixels - no data island, no video
    // preamble or guard band (older DVI monitors lose the signal over them),
    // no HDMI sound
    p = raw_run(p, H_SYNC, sync_word[vs << 1]);
    if (active) {
        p = raw_run(p, H_BP, SYNC_V1_H1);
        *p++ = HSTX_CMD_TMDS | H_ACTIVE;
    } else {
        p = raw_run(p, H_BP + H_ACTIVE, sync_word[vs << 1 | 1]);
    }
    return (uint32_t)(p - d);
}

static void __not_in_flash_func(dma_irq)(void) {
    uint ch = dma_pong ? DMACH_PONG : DMACH_PING;
    dma_channel_hw_t *c = &dma_hw->ch[ch];
    dma_hw->intr = 1u << ch;
    dma_pong = !dma_pong;

    if (v_line < V_TOTAL - V_ACTIVE) {
        uint32_t *d = cmdbuf[v_line & 1];
        c->read_addr = (uintptr_t)d;
        c->transfer_count = build_cmd(d, v_line);
    } else if (!cmd_posted) {
        uint32_t *d = cmdbuf[v_line & 1];
        c->read_addr = (uintptr_t)d;
        c->transfer_count = build_cmd(d, v_line);
        cmd_posted = true;
        // Prepare the pixels this command list leads into.  The previous line's
        // pixels are being sent from the other buffer meanwhile.
        // frank-amiga: a row's buffer is linebuf[row & 1], and its second output
        // line shows the expansion its first made (but an interlaced row's, whose
        // two lines differ): half the expanding for a 2x mode, ~4% of core 1.
        // The buffer stays untouched meanwhile: the next row goes to the other.
        // An interlaced row's second line goes to linebuf[2]: [row & 1] still
        // sends its first (the two lines differ), and the next row's lines go
        // to the other.
        int sub;
        const int row = fb_out(v_line, &sub);
        next_px = black_line;
        if (row >= 0) {
            const bool lace = fb[row].mode == AMIGA_ROW_LACE4;
            const bool dark = crt_dark && !lace && sub;   // the CRT look's scanline
            const video_window_t *w = video_window();
            uint32_t *buf = linebuf[lace && sub ? 2 : row & 1];
            if (sub == 0 || row != last_row || lace) {
                expand_line(buf + w->x / 2, &fb[row], dark ? 0 : sub, w->col, w->cols);
                if (crt_grille && !lace) crt_tint(buf + w->x / 2, w->cols);
                last_row = row;
            }
            if (dark) {   // a darker copy of the row's first line, sent while that one is
                crt_dark_copy(linebuf[2] + w->x / 2, buf + w->x / 2, w->cols);
                buf = linebuf[2];
            }
            next_px = buf;
        }
    } else {
        c->read_addr = (uintptr_t)next_px;
        c->transfer_count = H_ACTIVE / 2;
        cmd_posted = false;
    }
    if (!cmd_posted) {
        lines++;
        if (++v_line == V_TOTAL) { v_line = 0; frames++; }
    }
}

static void hstx_setup(uint32_t pixel_hz) {
    const uint32_t sys = clock_get_hz(clk_sys);
    const uint32_t want = 5 * pixel_hz;              // 5 clk_hstx per pixel
    uint32_t div = (sys + want / 2) / want;
    if (div < 1) div = 1;
    clock_configure_int_divider(clk_hstx, 0, CLOCKS_CLK_HSTX_CTRL_AUXSRC_VALUE_CLK_SYS, sys, div);

    // TMDS encoder input: 0x0RGB nibbles. Lane 2 = red (bits 11:8), lane 1 =
    // green (7:4), lane 0 = blue (3:0); each rotated so its nibble sits at 7:4.
    hstx_ctrl_hw->expand_tmds =
        3  << HSTX_CTRL_EXPAND_TMDS_L2_NBITS_LSB | 4  << HSTX_CTRL_EXPAND_TMDS_L2_ROT_LSB |
        3  << HSTX_CTRL_EXPAND_TMDS_L1_NBITS_LSB | 0  << HSTX_CTRL_EXPAND_TMDS_L1_ROT_LSB |
        3  << HSTX_CTRL_EXPAND_TMDS_L0_NBITS_LSB | 28 << HSTX_CTRL_EXPAND_TMDS_L0_ROT_LSB;
    // Two pixels per FIFO word (the same pixel twice: horizontal doubling).
    hstx_ctrl_hw->expand_shift =
        2  << HSTX_CTRL_EXPAND_SHIFT_ENC_N_SHIFTS_LSB | 16 << HSTX_CTRL_EXPAND_SHIFT_ENC_SHIFT_LSB |
        1  << HSTX_CTRL_EXPAND_SHIFT_RAW_N_SHIFTS_LSB | 0  << HSTX_CTRL_EXPAND_SHIFT_RAW_SHIFT_LSB;
    hstx_ctrl_hw->csr = 0;
    hstx_ctrl_hw->csr =
        HSTX_CTRL_CSR_EXPAND_EN_BITS |
        5u << HSTX_CTRL_CSR_CLKDIV_LSB |
        5u << HSTX_CTRL_CSR_CLKPHASE_LSB |            // clock starts high (pico-speccy)
        5u << HSTX_CTRL_CSR_N_SHIFTS_LSB |
        2u << HSTX_CTRL_CSR_SHIFT_LSB |
        HSTX_CTRL_CSR_EN_BITS;

    // Pin map: frank-sdk's (drivers/video/hstx/psx_video.c) from the board file:
    // the board's own pair order where it has one (video.hdmi.pairs), else the
    // clock pair at 0/1 and the data pairs from 2, each wired N/P (first pin
    // inverted), blue first or (rgb_not_bgr false) red first.
#if FRANK_VIDEO_HDMI_HAS_PAIRS
    static const uint8_t pair_lane[4] = {FRANK_VIDEO_HDMI_PAIR0_LANE, FRANK_VIDEO_HDMI_PAIR1_LANE,
                                         FRANK_VIDEO_HDMI_PAIR2_LANE, FRANK_VIDEO_HDMI_PAIR3_LANE};
    static const uint8_t pair_pfirst[4] = {FRANK_VIDEO_HDMI_PAIR0_PFIRST, FRANK_VIDEO_HDMI_PAIR1_PFIRST,
                                           FRANK_VIDEO_HDMI_PAIR2_PFIRST, FRANK_VIDEO_HDMI_PAIR3_PFIRST};
    for (uint pair = 0; pair < 4; ++pair) {
        const uint lane = pair_lane[pair];
        const uint32_t sel = lane == 3 ? HSTX_CTRL_BIT0_CLK_BITS
                                       : (lane * 10) << HSTX_CTRL_BIT0_SEL_P_LSB | (lane * 10 + 1) << HSTX_CTRL_BIT0_SEL_N_LSB;
        hstx_ctrl_hw->bit[pair * 2] = sel | (pair_pfirst[pair] ? 0 : HSTX_CTRL_BIT0_INV_BITS);
        hstx_ctrl_hw->bit[pair * 2 + 1] = sel | (pair_pfirst[pair] ? HSTX_CTRL_BIT0_INV_BITS : 0);
    }
#else
    hstx_ctrl_hw->bit[1] = HSTX_CTRL_BIT0_CLK_BITS;
    hstx_ctrl_hw->bit[0] = HSTX_CTRL_BIT0_CLK_BITS | HSTX_CTRL_BIT0_INV_BITS;
    for (int pair = 0; pair < 3; pair++) {
#if defined(FRANK_VIDEO_HDMI_RGB_NOT_BGR) && !FRANK_VIDEO_HDMI_RGB_NOT_BGR
        const int lane = 2 - pair;
#else
        const int lane = pair;
#endif
        uint32_t sel = (uint32_t)(lane * 10) << HSTX_CTRL_BIT0_SEL_P_LSB |
                       (uint32_t)(lane * 10 + 1) << HSTX_CTRL_BIT0_SEL_N_LSB;
        hstx_ctrl_hw->bit[2 + 2 * pair]     = sel | HSTX_CTRL_BIT0_INV_BITS;
        hstx_ctrl_hw->bit[2 + 2 * pair + 1] = sel;
    }
#endif
    for (int i = 0; i < 8; i++) {
        uint pin = (uint)(HDMI_BASE_PIN + i);
        gpio_set_function(pin, GPIO_FUNC_HSTX);
        gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_12MA);
        gpio_set_slew_rate(pin, GPIO_SLEW_RATE_FAST);
    }
}

void hdmi_start(const amiga_row_t *framebuffer) {
    fb = framebuffer;
    const video_timing_t *t = video_timing();
    H_FP = t->h_fp; H_SYNC = t->h_sync; H_BP = t->h_bp; H_ACTIVE = t->h_active;
    V_FP = t->v_fp; V_SYNC = t->v_sync; V_ACTIVE = t->v_active;
    V_TOTAL = t->v_fp + t->v_sync + t->v_bp + t->v_active;
    const uint32_t h_total = H_FP + H_SYNC + H_BP + H_ACTIVE;
    // A 50 Hz mode paces the emulation by its frames; another by the 20 ms of a
    // PAL frame in its lines (640x480 @60: 630, a whole number).
    pace_lines = t->hz == 50 ? V_TOTAL : t->pixel_hz / h_total / 50;
#if !AMIGA_DVI
    hdmi_audio_init(t->pixel_hz, h_total, V_TOTAL);   // the DVI build sends no sound: never started
#endif
    v_line = 2;                      // the two channels below are pre-loaded with lines 0 and 1
    cmd_posted = false;
    dma_pong = false;
    hstx_setup(t->pixel_hz);

    // Lines 0 and 1 (vertical front porch) are pre-loaded; the IRQ takes over at
    // line 2, whose list replaces line 0's once that has been read.
    const uint32_t n0 = build_cmd(cmdbuf[0], 0), n1 = build_cmd(cmdbuf[1], 1);
    dma_channel_config c = dma_channel_get_default_config(DMACH_PING);
    channel_config_set_chain_to(&c, DMACH_PONG);
    channel_config_set_dreq(&c, DREQ_HSTX);
    dma_channel_configure(DMACH_PING, &c, &hstx_fifo_hw->fifo, cmdbuf[0], n0, false);
    c = dma_channel_get_default_config(DMACH_PONG);
    channel_config_set_chain_to(&c, DMACH_PING);
    channel_config_set_dreq(&c, DREQ_HSTX);
    dma_channel_configure(DMACH_PONG, &c, &hstx_fifo_hw->fifo, cmdbuf[1], n1, false);

    dma_hw->ints0 = (1u << DMACH_PING) | (1u << DMACH_PONG);
    dma_hw->inte0 = (1u << DMACH_PING) | (1u << DMACH_PONG);
    irq_set_exclusive_handler(DMA_IRQ_0, dma_irq);
    irq_set_enabled(DMA_IRQ_0, true);
    bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
    dma_channel_start(DMACH_PING);
}

uint32_t hdmi_frames(void) { return frames; }
// Framebuffer row 0 begins at v_line V_TOTAL - V_ACTIVE + the window's y (a
// smaller mode's first row is no row 0: main.c's 70% then lands a little early).
uint32_t hdmi_lines(void) { return lines + 2 + V_ACTIVE - (uint32_t)video_window()->y; }
uint32_t hdmi_frame_lines(void) { return pace_lines; }
uint32_t hdmi_late_lines(void) { return 0; }
uint32_t hdmi_stalled_lines(void) { return 0; }
void hdmi_core1_cycles(uint32_t *irq, uint32_t *enc) { *irq = *enc = 0; }
