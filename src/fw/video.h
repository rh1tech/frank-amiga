#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "amiga.h"
#include "video_modes.h"

#ifndef AMIGA_DVI
#define AMIGA_DVI 0
#endif
#ifndef AMIGA_COMPOSITE
#define AMIGA_COMPOSITE 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Video output of the AMIGA_FB_H framebuffer rows (amiga.h), at 720x576 or in
// another Video > Output > Mode (video_modes.h): HDMI (video_hstx.c, or video_pio.c on
// boards without HSTX pins), or VGA (video_vga.c) when a VGA resistor ladder is
// on the same pins.  720x576 is 50.06 Hz on HDMI, 49.97 Hz on VGA.

// Probe the display pins (VGA ladder or HDMI connector, as pico-speccy decides it).
// Call once at boot, before video_start(); takes ~130 ms.
void video_select(void);
bool video_is_vga(void);
// "VGA", "HDMI" or "DVI" (the DVI build, or plain DVI now), with "PIO" when the
// PIO back-end runs it.
const char *video_out_name(void);
int  video_out(void);               // VIDEO_OUT_* of this board and display

// Plain DVI on the HDMI output: no data islands, preambles or guard bands, so
// no HDMI sound - what every monitor shows. As frank-sdk's: HDMI only while the
// sound goes to HDMI (settings_apply_sound), and DVI for the rest of the boot
// once frank_video_force_dvi() is called (DEL held at power-on, frank_input).
// The DVI build is DVI whatever is asked.  Read by the scan-out at every line.
extern volatile bool video_plain_dvi;
// The CRT look (frank-nes's), on the HSTX output: mode 0 off, 1 scanlines (a
// row's second output line darker, by strength 0..10), 2 scanlines and an
// aperture grille. The PIO and VGA outputs ignore it.
void video_set_crt(int mode, int strength);
void video_set_dvi(bool dvi);
void frank_video_force_dvi(void);
bool frank_video_dvi_forced(void);
bool video_del_at_power_on(void);   // frank_video_force_dvi() was called (the DVI build too)

// The mode to start in (after video_select()): `vm` if this scanout runs it at
// clk_sys `mhz`, else 720x576.  Returns the mode taken.
int  video_set_mode(int vm, int mhz);
int  video_mode(void);
void video_follow_picture(void);    // after each frame: the short modes follow the picture
// Video > Picture > Position (0 / 1): where a window smaller than the picture
// sits in it (640x480).  Takes hold from the next output line.
void video_set_hpos(int hpos);
// The running mode's timing and window.  Read by the scanout IRQs: plain data.
extern video_timing_t video_cur_timing;
extern video_window_t video_cur_window;
static inline const video_timing_t *video_timing(void) { return &video_cur_timing; }
static inline const video_window_t *video_window(void) { return &video_cur_window; }

// Video > Picture > Scanlines (Config::scanlines): each framebuffer row is two
// output lines, and with this the second is darker - VIDEO_SCAN_LIGHT to 3/4,
// VIDEO_SCAN_DARK to half.  An interlaced row (AMIGA_ROW_LACE4: each line its
// own field) is left alone.  Read by the scanout line by line: live.
enum { VIDEO_SCAN_OFF, VIDEO_SCAN_LIGHT, VIDEO_SCAN_DARK };
extern volatile uint8_t video_scanlines;
// A 0x0RGB colour (or two, one in each half of a word) on such a line: each
// nibble less a quarter, or halved - no borrow crosses a nibble.
static inline uint32_t video_dim(uint32_t c, int s) {
    return s == VIDEO_SCAN_DARK ? (c >> 1) & 0x07770777u
         : s == VIDEO_SCAN_LIGHT ? c - ((c >> 2) & 0x03330333u) : c;
}

// Start scanout. Call on the core that will own the DMA IRQ (core 1).  HDMI also
// carries the sound in its data islands, fed by audio_out.c's tick (hdmi_audio.c).
void video_start(const amiga_row_t *framebuffer);

// Number of output frames completed.
uint32_t video_frames(void);
// Output lines begun, counted so that a multiple of video_frame_lines() is the
// first line of a picture (row 0 of the framebuffer); main.c paces the frames
// to a line of it.
uint32_t video_lines(void);
uint32_t video_frame_lines(void);
// Output lines sent before core 1 had encoded them (PIO HDMI; 0 elsewhere).
uint32_t video_late_lines(void);
// Output lines in which the serializer ran dry (PIO HDMI; 0 elsewhere).
uint32_t video_stalled_lines(void);
// Core 1's cycles so far in the scanout's line IRQ and line building (PIO HDMI;
// 0 elsewhere): its share of core 1 next to the render (amiga_render_pump).
void video_core1_cycles(uint32_t *irq, uint32_t *enc);

// The back-ends.
void hdmi_start(const amiga_row_t *framebuffer);
uint32_t hdmi_frames(void);
uint32_t hdmi_lines(void);
uint32_t hdmi_frame_lines(void);
uint32_t hdmi_late_lines(void);
uint32_t hdmi_stalled_lines(void);
void hdmi_core1_cycles(uint32_t *irq, uint32_t *enc);
// PIO HDMI only: `size` bytes of its memory for VGA, which runs instead of it (or NULL).
void *hdmi_spare(uint32_t size);
void video_composite_window(void);   // the composite build's 320x240 window
void video_composite_hires(bool on); // its 640x480 interlaced, for the menus
void video_composite_ntsc(bool on);  // NTSC instead of PAL: before video_start
void vga_start(const amiga_row_t *framebuffer);
uint32_t vga_frames(void);
uint32_t vga_lines(void);
uint32_t vga_frame_lines(void);
uint32_t vga_late_lines(void);
// Video > Output > Colour (Config::vga_colour): how a 4-bit channel reaches the
// ladder's 2 bits.  Live; before vga_start it only picks the first tables.
enum { VGA_COLOUR_DITHER, VGA_COLOUR_CHECKER, VGA_COLOUR_SOLID, VGA_COLOUR_DITHER4 };
void vga_set_colour(int mode);

#ifdef __cplusplus
}
#endif
