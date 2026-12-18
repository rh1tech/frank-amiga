// frank-amiga (one chip): the settings, as static fields, kept in the card's
// /amiga/frank-amiga.ini (key=value lines, written to a .tmp and renamed over
// the file). The class is pico-amiga's (src/pico/app/Config.h), its storage
// pico-speccy's storage.nvs format; the file and the keys the two-chip build
// shares (machine, kick, df0..df3, hdf) are frank-amiga's, so one card serves
// both builds.
//
// load() runs once the card is mounted; a key that is missing or unreadable
// keeps its compiled-in default. save() refuses to overwrite a file it could
// not read.
#pragma once
#include <stdint.h>
#include <string>

class Config {
public:
    // Input
    static uint16_t mouse_sens;     // Q8 multiplier on HID counts (256 = 1:1)
    static uint8_t  tv_ntsc;        // composite: NTSC instead of PAL (from the next start)
    static uint8_t  crt;            // the CRT look (HSTX): 0 off, 1 scanlines, 2 scanlines + grille
    static uint8_t  crt_strength;   // how dark the scanlines are, 0..10
    static uint8_t  scanlines;      // PIO HDMI and VGA: 0 off, 1 light, 2 dark (video_scanlines)
    static uint8_t  vga_colour;     // VGA: 0 dither 2x2, 1 checkerboard, 2 solid, 3 dither 4x4 (vga_set_colour)
    static uint8_t  mouse_invert;   // 1: the mouse's Y the other way round (frank-sdk hands it up = +)
    static bool     CursorAsJoy;    // cursor keys + Right Ctrl/Alt drive the joystick in port 2 (Win+J)
    static bool     KeyAsMouse;     // the keypad drives the port 1 mouse (Win+M, input.cpp keypad_mouse)
    static uint8_t  joy_swap;       // 1: the first pad is port 1's joystick, the second port 2's
    // Sound
    static uint8_t  audio_out;      // 0 both (HDMI and the analog output frank-sdk finds), 1 HDMI only, 2 analog only
    static uint8_t  volume;         // 0..16 (16 = full scale)
    static uint8_t  audio_filter;   // 0 auto (by machine), 1 A500, 2 A1200, 3 off (amiga_set_audio_filter)
    static uint8_t  stereo_sep;     // percent: 100 (the Amiga's), 75, 50, 25, 0 (mono)
    static uint8_t  drive_sound;    // 0 off, 1 quiet, 2 normal, 3 loud (amiga_set_drive_sound)
    // Video
    static uint8_t  hdmi_vmode;     // video_modes.h VM_*; read at boot, a change reboots
    static uint8_t  vga_vmode;
    static uint8_t  hpos;           // picture position: 0 centred, 1 left overscan
    static bool     vcentre;        // centre short pictures vertically (amiga_set_vcentre)
    static bool     disk_led;       // the drive icon (stats.c)
    static bool     frame_skip;     // skip drawing frames that run late (main.c, amiga_set_render_skip)
    static bool     meter;          // the performance meter (stats.c)
    // Machine (machine.cpp)
    static std::string hdf;         // the IDE master's hard disk image (card path), "" = none
    static std::string hdf_raw;     // or an SD window: "mode:part:lba:len" (mode 1 read-only, 2 writable)
    static std::string hdf2;        // the IDE slave's, as hdf / hdf_raw
    static std::string hdf2_raw;
    static std::string cd;          // the CD32's disc: an .iso or .cue (card path), "" = none
    static uint8_t  a600_chip;      // the A600's chip RAM in MB: 1, or 2 (an A601)
    static uint8_t  fast_ram;       // the A600's / A1200's Zorro II fast RAM, MB: 0, 1, 2, 4
    static uint8_t  chip_bus;       // A1200 chip bus: 0 off, 1 stock, 2 with cache credit, 3 auto (amiga_set_chip_bus)
    static uint8_t  diag_cpu;       // DiagROM on a 68000 (0) or a 68EC020 (1)
    static uint8_t  machine;        // 0 A500, 1 A500+, 2 A600, 3 A1200, 4 CD32
    static std::string kick;        // built-in ROM id (roms.h), or "sd" = kick_file from the card
    static std::string kick_file;   // the Kickstart image on the card
    static std::string df0;         // DF0's disk ("" = empty drive) or an .m3u set
    static bool     df0_wp;         // DF0 write-protected
    static uint8_t  drives;         // floppy drives: 0 Auto (one per disk of a set), 1..4
    static uint8_t  df0_disk;       // df0 is an .m3u disk set: the disk in the drive (0-based)
    static uint8_t  floppy_speed;   // 1 (a real drive), 2, 4, 8 (amiga_set_floppy_speed)
    static bool     warp_load;      // warp while a disk loads (settings_warp)
    static bool     warp;           // as fast as the board goes, silent (Win+F2; main.c); never saved
    // Snapshots (snapshot.cpp)
    static uint8_t  persist_slot;   // the quick slot (1..40)

    static void load();
    static bool save();
    // A new video mode is kept only once the user has seen it: before the reboot
    // into it the modes it replaces go to a side file, and the boot that finds it
    // asks (pico-speccy's savePendingVideoMode).
    static void savePendingVideoMode();
    static bool loadPendingVideoMode(uint8_t& hdmi_vm, uint8_t& vga_vm);
    static void clearPendingVideoMode();
    static bool loaded;             // the file was read (or written) this session
};

#define AMIGA_HOME   "/amiga"
#define FRANK_INI    AMIGA_HOME "/frank-amiga.ini"
