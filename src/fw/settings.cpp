// frank-amiga (one chip): the settings applied to the running machine, for the
// C side (main.c, machine.cpp, the menus). After pico-amiga's UiPlatform.cpp.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"
#include "app/Config.h"
#include "amiga.h"
#include "audio_out.h"
#include "hdmi_audio.h"
#include "video.h"
#include <stdio.h>
#include "pico/stdlib.h"
#include "frank/platform.h"

extern "C" {

void settings_load(void) { Config::load(); }
bool settings_save(void) { return Config::save(); }
bool settings_tv_ntsc(void) { return Config::tv_ntsc; }
void settings_use_aros(bool save) {
    Config::kick = "aros";
    if (save) Config::save();
}

bool settings_frame_skip(void) { return Config::frame_skip; }
int  settings_audio_out(void) { return Config::audio_out; }
bool settings_meter(void) { return Config::meter; }
bool settings_disk_led(void) { return Config::disk_led; }
int  settings_video_mode(void) { return video_is_vga() ? Config::vga_vmode : Config::hdmi_vmode; }

void settings_apply_video(void) {
    video_set_crt(Config::crt, Config::crt_strength);
    video_scanlines = Config::scanlines;   // PIO HDMI and VGA (HSTX: the CRT look)
#ifdef AMIGA_HAVE_VGA
    vga_set_colour(Config::vga_colour);
#endif
    video_set_hpos(Config::hpos);
    amiga_set_fb_x0(Config::hpos ? AMIGA_FB_X0_WIDE : AMIGA_FB_X0_CENTRE);
    amiga_set_vcentre(Config::vcentre);
    amiga_render_async(true);            // Denise's rendering on core 1, always
    settings_apply_chip_bus();
}

// The A1200's chip bus (a 68EC020 machine): off, a stock A1200's, or with its
// instruction cache counted (amiga_set_chip_bus_params).
void settings_apply_chip_bus(void) {
    amiga_set_chip_bus(Config::chip_bus != 0);
    amiga_set_chip_bus_params(Config::chip_bus == 2 ? 2 : 6, 16);
    amiga_set_chip_bus_auto(Config::chip_bus == 3);   // stock, the cache's speed while the music lags
}

// DEL held at power-on (frank_input: plain DVI this boot): the picture and the
// sound back to their defaults - the board's own sound output, which keeps the
// HDMI output plain DVI on the next boots too, and the default video mode -
// saved; a board in another mode restarts in that one.
void settings_dvi_check(void) {
    static bool done;
    if (done || !video_del_at_power_on()) return;
    done = true;
    Config::audio_out = 2;
    settings_apply_sound();
    uint8_t &vm = video_is_vga() ? Config::vga_vmode : Config::hdmi_vmode;
    const uint8_t def = video_is_vga() ? 0 : AMIGA_DEFAULT_VMODE;
    const bool restart = video_mode() != def;
    vm = def;
    const bool saved = Config::save();
    printf("DEL at power-on: DVI, the board's sound output, video mode %d%s%s\n", def,
           saved ? ", saved" : " (no card: not saved)", restart ? "; restarting in it" : "");
    if (restart) {
        sleep_ms(100);
        frank_reboot_clean(false);
    }
}

void settings_apply_sound(void) {
    audio_set_volume(Config::volume * 16);
#if !AMIGA_DVI
    hdmi_audio_set_enabled(Config::audio_out != 2);
#endif
    video_set_dvi(Config::audio_out == 2);   // the board's output only: plain DVI
    // The output stage (Audio > Filter, Stereo separation, Drive sound) and the
    // floppy's speed (Drives): the core's, kept across its resets.
    amiga_set_audio_filter(Config::audio_filter);
    amiga_set_stereo_sep(Config::stereo_sep);
    amiga_set_drive_sound(Config::drive_sound);
    amiga_set_floppy_speed(Config::floppy_speed);
}

// Warp (main.c, every frame): Win+F2, or Drives > Warp while loading with a disk
// transfer in the last half second of Amiga time.  Not the motor alone: games
// leave it on after loading (pico-amiga: IK+ played its demo in warp).
bool settings_warp(void) {
    if (Config::warp) return true;
    if (!Config::warp_load) return false;
    amiga_floppy_t st;
    amiga_floppy_status(&st);
    return st.drive >= 0 && st.motor && (st.dma || st.idle < 25);
}
void settings_toggle_warp(void) { Config::warp = !Config::warp; }

}  // extern "C"
