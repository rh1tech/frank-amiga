// frank-amiga (one chip): the settings (app/Config.h) as the C side sees them.
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

void settings_load(void);            // from the mounted card (compiled-in defaults without one)
bool settings_save(void);
bool settings_tv_ntsc(void);         // composite: NTSC (Display > TV system)
void settings_use_aros(bool save);   // the built-in AROS as the Kickstart; saved to the card if `save`
bool settings_frame_skip(void);      // skip drawing frames that run late
int  settings_audio_out(void);       // 0 HDMI + analog, 1 HDMI only, 2 analog only
bool settings_meter(void);           // the performance meter
bool settings_disk_led(void);        // the drive icon
int  settings_video_mode(void);      // video_modes.h VM_* of the display in use
void settings_apply_video(void);     // picture position, centring, the render core
void settings_apply_chip_bus(void);  // the A1200's chip bus -> amiga_set_chip_bus(_params)
void settings_apply_sound(void);     // volume, HDMI sound, the output stage, the floppy's speed
void settings_dvi_check(void);       // DEL at power-on: DVI, the defaults (fw_service)
bool settings_warp(void);            // warp now: Win+F2, or Warp while loading with a disk loading
void settings_toggle_warp(void);     // Win+F2

#ifdef __cplusplus
}
#endif
