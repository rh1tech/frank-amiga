// RP2350 host layer for the Omega Amiga emulator.
// Replaces the SDL2-based Host.h/Host.c with bare-metal equivalents.
//
// The framebuffer is written to PSRAM; keyboard/mouse entry points remain
// stubs until USB HID support is added.
// PicoDVI is implemented when OMEGA_ENABLE_HDMI is enabled; VGA-PIO and
// SPI-TFT remain possible alternative backends.

#pragma once
#include <stdint.h>
#include "../omega/VideoStandard.h"

// Screen dimensions that the Omega DMA engine renders into
#define SCREEN_W 640
#ifdef PICO_BUILD
// The RP2350's 8 MB PSRAM map reserves a fixed 1 MB ARGB framebuffer.
#define SCREEN_H 400
// Full-width LORES modes use alternate beam rows.  Keep the complete NTSC
// field here: a 200-row scratch buffer preserves only the upper 100 logical
// rows of the Kickstart 1.3 insert-disk artwork.
#define HOST_RASTER_H SCREEN_H
#else
#define SCREEN_H OMEGA_VIDEO_NATIVE_HEIGHT
// Native LORES DMA can occupy every PAL/NTSC beam row before presentation
// deinterlaces it.  Keep the complete field so artwork near the bottom is
// not truncated; HIRES presentation still consumes only SCREEN_H / 2 rows.
#define HOST_RASTER_H SCREEN_H
#endif

// Omega's DMA renderer produces an intermediate beam raster.  Kickstart's
// DMA fetch window contains pipeline/overscan words around the visible data.
// The host presentation step clips that raster into a 640x400 image and
// doubles scanlines vertically.
#define HOST_RASTER_W       640
#define HOST_RASTER_PIXELS  (HOST_RASTER_W * HOST_RASTER_H)
#define HOST_VISIBLE_X0     40
#define HOST_VISIBLE_X1     596
#define HOST_FETCH_LEAD     24
#define HOST_CONTENT_Y      44

// Host state – RP2350 flavour (no SDL types here)
typedef struct {
    int rasterRow;  // destination row in the intermediate DMA raster
    int rasterX;    // destination pixel within rasterRow
    int displayIsLores; // mode used by the most recently rendered bitplane row

    // Pointer to the 32-bit ARGB framebuffer in PSRAM
    void *pixels;
} Host_t;

extern Host_t host;

// Raster writes go through the host: hostRasterPixels() returns where the
// planar converter writes `width` ARGB pixels for raster (row, x), and
// hostRasterWritten() reports them afterwards. Writes along a row are
// contiguous. On the RP2350 HDMI build the host either records the written
// [min, max) columns per raster row, so the raster never needs clearing, or
// converts the pixels straight to RGB332 into the SRAM scanout frame.
#if defined(PICO_BUILD) || defined(FRANK_NATIVE_BOARD)
uint32_t *hostRasterPixels(int row, int x);
void hostRasterWritten(int row, int x, int width);
#else
static inline uint32_t *hostRasterPixels(int row, int x) {
    return &((uint32_t *)host.pixels)[row * HOST_RASTER_W + x];
}
static inline void hostRasterWritten(int row, int x, int width) {
    (void)row; (void)x; (void)width;
}
#endif

// Direct indexed rendering (RP2350 HDMI): while hostDirectActive, the DMA
// hands every bitplane block (HAM included) to these functions instead of
// hostRasterPixels()/hostRasterWritten().
#if (defined(PICO_BUILD) && OMEGA_ENABLE_HDMI) || defined(FRANK_NATIVE_BOARD)
extern int hostDirectActive;
// One sprite (or attached pair) on raster row `row` from raster column x
// (lores pixels, each 2 columns wide): colour base register, attached,
// behind the playfield, planes a/b (and c/d for an attached pair), bit 15
// leftmost.
void hostDirectSprite(int row, int x, int colour_base, int attached,
                      int behind, uint16_t a, uint16_t b, uint16_t c,
                      uint16_t d);
// frank-amiga: n (1..4) such pieces from column x, piece k at x + 32 k (a
// wide AGA sprite at one position): one message. res: the AGA sprite
// resolution (0 lores, 1 hires, 2 superhires): a pixel is 2, 1 or half a
// column, so pieces are 32, 16 or 8 columns apart.
void hostDirectSpriteRun(int row, int x, int colour_base, int attached,
                         int behind, int res, int n, const uint16_t *a,
                         const uint16_t *b, const uint16_t *c,
                         const uint16_t *d);
// Core 1 work loop (never returns): converts the enqueued blocks into the
// scanout frame. Started by dvi_display.c after HSTX scanout is running.
void hostCore1Loop(void);
void hostDirectHires(int row, int x, uint16_t p1, uint16_t p2,
                     uint16_t p3, uint16_t p4);
void hostDirectLores(int row, int x, uint16_t p1, uint16_t p2, uint16_t p3,
                     uint16_t p4, uint16_t p5, uint16_t p6, int ham);
// Colour register `reg` was set from `old` to `value` (0x0RGB; AGA:
// register 0..255, 0xRRGGBB) at the
// current beam position: pixels from that position on show it, even
// within a block already drawn or in the border.
void hostDirectColour(int reg, uint32_t old, uint32_t value);
// End of a line (`row`: its image row, or -1 outside the image; `drawn`:
// it had bitplane blocks): its messages go to core 1, or MSG_ROW_SAME if
// the row is unchanged, and a row without blocks shows COLOR00 as it is
// now (Copper colour changes outside the display window).
void hostDirectRowEnd(int row, int drawn);
// The line's first raster column reference (dmaBeamColumn()) and HAM,
// whenever the DMA recomputes them; a colour write is placed with the
// latest.
void hostLineLayout(int first, int ham);
// frank-amiga: raster row `row` shows bitplane pixels only in raster columns
// [x0, x1) (the horizontal display window); sent before the row's first
// block when the window hides some of the image. Core 1 applies it where it
// writes the row, after every plane set is placed at its own scroll.
void hostDirectClip(int row, int x0, int x1);
// frank-amiga AGA: a 16-pixel block of 8 planes (p[0] plane 1, bit 15
// leftmost) at raster (row, x), `width` raster columns wide (32 LORES, 16
// HIRES, 8 SUPERHIRES), drawn in the Lisa mode last given to
// hostDirectAgaMode() (HostRing.h X_MODE word).
void hostDirectAga(int row, int x, int width, const uint16_t *p);
void hostDirectAgaMode(uint32_t mode);
// A fetch unit's `words` blocks at once: block w is data[plane][w], planes
// outside `mask` zero; columns x, x + width, ...
void hostDirectAgaUnit(int row, int x, int width, int words,
                       const uint16_t (*data)[4], unsigned mask);
#else
static inline void hostDirectAga(int row, int x, int width, const uint16_t *p) {
    (void)row; (void)x; (void)width; (void)p;
}
static inline void hostDirectAgaMode(uint32_t mode) { (void)mode; }
static inline void hostDirectAgaUnit(int row, int x, int width, int words,
                                     const uint16_t (*data)[4], unsigned mask) {
    (void)row; (void)x; (void)width; (void)words; (void)data; (void)mask;
}
static inline void hostDirectClip(int row, int x0, int x1) {
    (void)row; (void)x0; (void)x1;
}
static inline void hostLineLayout(int first, int ham) { (void)first; (void)ham; }
static inline void hostDirectColour(int reg, uint32_t old, uint32_t value) {
    (void)reg; (void)old; (void)value;
}
static inline void hostDirectRowEnd(int row, int drawn) {
    (void)row; (void)drawn;
}
#define hostDirectActive 0
static inline void hostDirectSprite(int row, int x, int colour_base,
                                    int attached, int behind, uint16_t a,
                                    uint16_t b, uint16_t c, uint16_t d) {
    (void)row; (void)x; (void)colour_base; (void)attached; (void)behind;
    (void)a; (void)b; (void)c; (void)d;
}
static inline void hostDirectSpriteRun(int row, int x, int colour_base,
                                       int attached, int behind, int res, int n,
                                       const uint16_t *a, const uint16_t *b,
                                       const uint16_t *c, const uint16_t *d) {
    (void)row; (void)x; (void)colour_base; (void)attached; (void)behind;
    (void)res; (void)n; (void)a; (void)b; (void)c; (void)d;
}
static inline void hostDirectHires(int row, int x, uint16_t p1, uint16_t p2,
                                   uint16_t p3, uint16_t p4) {
    (void)row; (void)x; (void)p1; (void)p2; (void)p3; (void)p4;
}
static inline void hostDirectLores(int row, int x, uint16_t p1, uint16_t p2,
                                   uint16_t p3, uint16_t p4, uint16_t p5,
                                   uint16_t p6, int ham) {
    (void)row; (void)x; (void)p1; (void)p2; (void)p3; (void)p4;
    (void)p5; (void)p6; (void)ham;
}
#endif

// X_MODE word: planes (0..8), resolution (0 lores, 1 hires, 2 superhires),
// HAM, extra half-brite (6 planes, KILLEHB clear), BPLCON4 BPLAM (XOR on
// colour numbers), BPLCON3 PF2OF (dual playfield: PF2's colour offset).
#define X_MODE_PLANES(m)  ((m) & 15u)
#define X_MODE_RES(m)     (((m) >> 4) & 3u)
#define X_MODE_HAM        (1u << 6)
#define X_MODE_EHB        (1u << 7)
#define X_MODE_BPLAM(m)   (((m) >> 8) & 255u)
#define X_MODE_PF2OF(m)   (((m) >> 16) & 7u)

// ── Pixel-conversion helpers (same signature as the SDL version) ──────────
void hiresPlanar2Chunky(uint32_t *pixBuff,
                        uint16_t p1, uint16_t p2, uint16_t p3, uint16_t p4);
void loresPlanar2Chunky(uint32_t *pixBuff,
                        uint16_t p1, uint16_t p2, uint16_t p3, uint16_t p4,
                        uint16_t p5, uint16_t p6);
void loresHAM2Chunky(uint32_t *pixBuff,
                     uint16_t p1, uint16_t p2, uint16_t p3, uint16_t p4,
                     uint16_t p5, uint16_t p6);
// ── Keyboard / mouse ──────────────────────────────────────────────────────
// Keys by SDL key code (original Omega table; the native SDL build).
void pressKey(uint16_t keyCode);
void releaseKey(uint16_t keyCode);
// One Amiga raw keycode (0x00-0x67) pressed or released (USB keyboards).
void hostAmigaKey(uint8_t code, int released);
// Set by Ctrl + both Amiga keys; the main loop calls cpu_keyboard_reset().
extern int hostResetRequested;

// ── Lifecycle ─────────────────────────────────────────────────────────────
void hostInit(void);
// Called once per frame: push framebuffer to display hardware, poll input
void hostDisplay(void);

void toggleLEDs(void);
