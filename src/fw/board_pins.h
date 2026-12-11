// frank-amiga (one chip): pico-amiga's display pin names from frank-sdk's
// board file (boards/<id>.yaml, the generated FRANK_* macros the SDK's board
// header carries). pico-amiga keyed its variants on board names; here they
// follow the wiring itself.
#pragma once
#include "pico.h"

#define HDMI_BASE_PIN FRANK_VIDEO_HDMI_BASE
#ifdef FRANK_VIDEO_VGA_BASE
#define VGA_BASE_PIN FRANK_VIDEO_VGA_BASE
#else
#define VGA_BASE_PIN FRANK_VIDEO_HDMI_BASE
#endif
// The clock pair after the data pairs, lanes in RGB order unswapped and not
// inverted: what pico-amiga called ZERO2 (the Waveshare RP2350-PiZero, Z0).
#if FRANK_VIDEO_HDMI_CLK > FRANK_VIDEO_HDMI_DATA && !FRANK_VIDEO_HDMI_INVERT_PAIRS
#define ZERO2 1
#endif

// The PIO the board file gives the display (pio.video), and whether that block
// needs the upper GPIO window (pins 16-47: the display on GPIO 32-39).
#ifdef AMIGA_VIDEO_PIO_INDEX                 // bench: another block than the board file's
#define VIDEO_PIO_BLOCK PIO_INSTANCE(AMIGA_VIDEO_PIO_INDEX)
#else
#define VIDEO_PIO_BLOCK PIO_INSTANCE(FRANK_PIO_VIDEO)
#endif
#if (FRANK_PIO_VIDEO == 0 && FRANK_PIO0_GPIO_BASE) || (FRANK_PIO_VIDEO == 1 && FRANK_PIO1_GPIO_BASE) || \
    (FRANK_PIO_VIDEO == 2 && FRANK_PIO2_GPIO_BASE)
#define VIDEO_PIO_GPIO_BASE16 1
#endif
