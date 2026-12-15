// Picks the display output, as pico-speccy's graphics_init() does: the first two
// display pins are probed with board_test_pins(); a VGA resistor ladder ties them
// together through the monitor-side load the way an HDMI connector does not.
#include "video.h"
#include "board.h"

#include "board_pins.h"

static bool vga;
static int  vmode = VM_640x480_60, vhpos;
video_timing_t video_cur_timing;
video_window_t video_cur_window;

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
void video_set_dvi(bool dvi) { video_plain_dvi = dvi || dvi_forced || AMIGA_DVI; }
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
