// Picks the display output, as pico-speccy's graphics_init() does: the first two
// display pins are probed with board_test_pins(); a VGA resistor ladder ties them
// together through the monitor-side load the way an HDMI connector does not.
#include "video.h"
#include "board.h"

#include "board_pins.h"
#include "hardware/gpio.h"
#include "pico/time.h"

static bool vga;
static int  vmode = VM_640x480_60, vhpos;
video_timing_t video_cur_timing;
video_window_t video_cur_window;
volatile uint8_t video_scanlines;

void video_select(void) {
#ifndef AMIGA_HAVE_VGA
    vga = false;                         // frank-amiga: no VGA ladder on this board
    return;
#endif
    const int code = board_test_pins(VGA_BASE_PIN, VGA_BASE_PIN + 1);
#if defined(ZERO2) || defined(PICO_DV)
    vga = code == 0x1F;
#else
    vga = code == 0 || code == 0x1F;
#endif
}

bool video_is_vga(void) { return vga; }

volatile bool video_plain_dvi = AMIGA_DVI;
static bool dvi_forced;

// DVI to HDMI while the output runs: the link drops for a quarter of a second,
// so that the sink takes it anew.  A sink that locked on the DVI picture (it
// never lost the clock) stayed in DVI and played no sound until its cable was
// put in again (frank-sdk 654d07c, hdmi_pio: a Xiaomi TV on Z0).  The HDMI
// pins' output enables are off, from before the first HDMI frame.
#define VIDEO_RELOCK_MS 250
static void hdmi_link_pins(bool on) {
    for (uint i = 0; i < 8; i++)
        gpio_set_oeover(HDMI_BASE_PIN + i, on ? GPIO_OVERRIDE_NORMAL : GPIO_OVERRIDE_LOW);
}

void video_set_dvi(bool dvi) {
    const bool now = dvi || dvi_forced || AMIGA_DVI;
    const bool relock = !vga && !AMIGA_COMPOSITE && video_plain_dvi && !now;
    if (relock) hdmi_link_pins(false);
    video_plain_dvi = now;
    if (relock) {
        busy_wait_ms(VIDEO_RELOCK_MS);   // more than a frame: HDMI lines by then
        hdmi_link_pins(true);
    }
}
void frank_video_force_dvi(void) { dvi_forced = true; video_plain_dvi = true; }
bool frank_video_dvi_forced(void) { return dvi_forced || AMIGA_DVI; }
bool video_del_at_power_on(void) { return dvi_forced; }

const char *video_out_name(void) {
    if (vga) return "VGA";
#if AMIGA_COMPOSITE
    return "Composite";
#endif
#if defined(VIDEO_PIO)
    return video_plain_dvi ? "DVI (PIO)" : "HDMI (PIO)";
#else
    return video_plain_dvi ? "DVI" : "HDMI";
#endif
}

int video_out(void) {
#ifdef VIDEO_PIO
    return vga ? VIDEO_OUT_VGA : VIDEO_OUT_PIO;
#else
    return vga ? VIDEO_OUT_VGA : VIDEO_OUT_HSTX;
#endif
}

int video_set_mode(int vm, int mhz) {
    if (!video_mode_timing(vm, video_out(), mhz, &video_cur_timing)) {
        vm = VM_640x480_60;
        video_mode_timing(vm, video_out(), mhz, &video_cur_timing);
    }
    vmode = vm;
    video_mode_window(&video_cur_timing, vhpos, &video_cur_window);
#if AMIGA_COMPOSITE
    video_composite_window();            // the field's 320x240, whatever the mode
#endif
    return vm;
}

int video_mode(void) { return vmode; }

// A mode shorter than the framebuffer (480 lines, or composite's field: 240 of
// its 288 rows) follows
// the picture: one of 240 rows or fewer is centred and shown whole, a taller
// one (a full PAL screen is 256) from its top - Workbench's title bar and the
// menus stay, the bottom rows go.  Centred on the standard window instead,
// 8 rows went at each end, the title bar with them.  A new place is taken once
// it held 25 frames (no jumping with a picture that flickers between sizes).
void video_follow_picture(void) {
    video_window_t *w = &video_cur_window;   // composite's 240 rows too (video_composite_window)
    if (w->rows >= AMIGA_FB_H) return;
    int first, last;
    if (!amiga_display_rows(&first, &last)) return;   // nothing shown: stay
    const int h = last - first + 1;
    int want = h <= w->rows ? first - (w->rows - h) / 2 : first;
    if (want < 0) want = 0;
    if (want > AMIGA_FB_H - w->rows) want = AMIGA_FB_H - w->rows;
    static int pending = -1, held;
    if (want == w->row) { pending = -1; return; }
    if (want != pending) { pending = want; held = 0; return; }
    if (++held >= 25) { w->row = want; pending = -1; }
}

void video_set_hpos(int hpos) {
    vhpos = hpos;
#if AMIGA_COMPOSITE
    return;                             // its window is its own (the framebuffer moves for Wide)
#endif
    video_window_t w;
    video_mode_window(&video_cur_timing, hpos, &w);
    video_cur_window.col = w.col;       // the only field a position moves
}

#ifndef AMIGA_HAVE_VGA                   // frank-amiga: boards without a VGA ladder
#define vga_start(fb) hdmi_start(fb)
#define vga_frames hdmi_frames
#define vga_lines hdmi_lines
#define vga_frame_lines hdmi_frame_lines
#define vga_late_lines hdmi_late_lines
#endif

void video_start(const amiga_row_t *framebuffer) {
    if (vga) vga_start(framebuffer);
    else     hdmi_start(framebuffer);
}

uint32_t video_frames(void) { return vga ? vga_frames() : hdmi_frames(); }
uint32_t video_lines(void) { return vga ? vga_lines() : hdmi_lines(); }
uint32_t video_frame_lines(void) { return vga ? vga_frame_lines() : hdmi_frame_lines(); }
uint32_t video_late_lines(void) { return vga ? vga_late_lines() : hdmi_late_lines(); }
uint32_t video_stalled_lines(void) { return vga ? 0 : hdmi_stalled_lines(); }
void video_core1_cycles(uint32_t *irq, uint32_t *enc) {
    if (vga) *irq = *enc = 0;
    else     hdmi_core1_cycles(irq, enc);
}
