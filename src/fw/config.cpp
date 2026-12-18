// frank-amiga (one chip): the settings (app/Config.h) in /amiga/frank-amiga.ini.
// The storage code is pico-amiga's (src/pico/app/Config.cpp, itself pico-speccy's
// NvsWriter / NvsLines), the file and the shared keys frank-amiga's.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/Config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <vector>
#include "ff.h"
#include "machine.h"

using std::string;
using std::vector;

uint16_t Config::mouse_sens   = 256;
uint8_t  Config::mouse_invert = 1;
uint8_t  Config::crt          = 0;
uint8_t  Config::tv_ntsc      = 0;
uint8_t  Config::crt_strength = 5;
bool     Config::CursorAsJoy  = false;
bool     Config::KeyAsMouse   = false;
uint8_t  Config::joy_swap     = 0;
uint8_t  Config::audio_out    = 0;
uint8_t  Config::volume       = 16;
uint8_t  Config::audio_filter = 0;
uint8_t  Config::stereo_sep   = 100;
uint8_t  Config::drive_sound  = 0;
uint8_t  Config::scanlines    = 0;
uint8_t  Config::vga_colour   = 0;
#ifndef AMIGA_DEFAULT_VMODE
#define AMIGA_DEFAULT_VMODE 3                // VM_720x576_50: the whole picture at the Amiga's rate
#endif
uint8_t  Config::hdmi_vmode   = AMIGA_DEFAULT_VMODE;
uint8_t  Config::vga_vmode    = 0;
uint8_t  Config::hpos         = 0;
bool     Config::vcentre      = false;
bool     Config::disk_led     = true;
bool     Config::frame_skip   = true;
bool     Config::meter        = false;
uint8_t  Config::machine      = 0;
uint8_t  Config::a600_chip    = 1;
uint8_t  Config::fast_ram     = 2;      // AROS lists its ROM as memory: programs that want "other memory" need real Fast RAM
uint8_t  Config::chip_bus     = 1;
uint8_t  Config::diag_cpu     = 0;
std::string Config::kick      = "ks13";
std::string Config::kick_file = AMIGA_HOME "/kick/kick.rom";
std::string Config::df0       = "";
std::string Config::hdf       = "";
std::string Config::hdf_raw   = "";
std::string Config::hdf2      = "";
std::string Config::hdf2_raw  = "";
std::string Config::cd        = "";
bool     Config::df0_wp       = false;
uint8_t  Config::df0_disk     = 0;
uint8_t  Config::floppy_speed = 4;
bool     Config::warp_load    = false;
bool     Config::warp         = false;
uint8_t  Config::persist_slot = 1;
uint8_t  Config::drives       = 0;
bool     Config::loaded       = false;

// The models as the two-chip build's ini spells them (machine=a1200).
static const char *const kMachineKey[MACHINE_COUNT] = { "a500", "a500+", "a600", "a1200", "cd32" };

// ---- reading -------------------------------------------------------------------------
// The parsed file: one buffer ('\n' -> '\0', '\r' dropped) plus a table of line starts.
struct NvsLines {
    string buf;
    vector<uint32_t> off;
    void split() {
        size_t start = 0;
        off.clear();
        for (size_t i = 0; i < buf.size(); ++i) {
            if (buf[i] == '\r') buf[i] = '\0';
            if (buf[i] == '\n') {
                buf[i] = '\0';
                off.push_back((uint32_t)start);
                start = i + 1;
            }
        }
        if (start < buf.size()) off.push_back((uint32_t)start);   // no trailing '\n'
    }
    bool read(FIL *f) {
        const FSIZE_t sz = f_size(f);
        buf.assign((size_t)sz, '\0');
        UINT br = 0;
        if (sz && (f_read(f, &buf[0], (UINT)sz, &br) != FR_OK || br != sz)) return false;
        split();
        return true;
    }
};

static bool nvs_get_str(const char *key, string &v, const NvsLines &sts) {
    const size_t kl = strlen(key);
    const char *base = sts.buf.c_str();
    for (uint32_t o : sts.off) {
        const char *s = base + o;
        if (strncmp(key, s, kl) == 0 && s[kl] == '=') {
            if (s[kl + 1] == '\0') return false;
            v = s + kl + 1;
            return true;
        }
    }
    return false;
}
static void nvs_get_b(const char *key, bool &v, const NvsLines &sts) {
    string t;
    if (nvs_get_str(key, t, sts)) v = t == "true" || t == "on" || t == "1";
}
static void nvs_get_u8(const char *key, uint8_t &v, const NvsLines &sts) {
    string t;
    if (nvs_get_str(key, t, sts)) v = (uint8_t)atoi(t.c_str());
}
static void nvs_get_u16(const char *key, uint16_t &v, const NvsLines &sts) {
    string t;
    if (nvs_get_str(key, t, sts)) v = (uint16_t)atoi(t.c_str());
}

void Config::load() {
    FIL f;
    if (f_open(&f, FRANK_INI, FA_READ) != FR_OK) return;   // no file yet: defaults
    NvsLines sts;
    const bool ok = sts.read(&f);
    f_close(&f);
    if (!ok) return;
    loaded = true;
    nvs_get_u16("mouse_sens",    mouse_sens,   sts);
    nvs_get_u8 ("mouse_invert",  mouse_invert, sts);
    {
        string t;
        if (nvs_get_str("tv", t, sts)) tv_ntsc = t == "ntsc";
    }
    nvs_get_u8 ("crt",           crt,          sts);
    if (crt > 2) crt = 0;
    nvs_get_u8 ("crt_strength",  crt_strength, sts);
    if (crt_strength > 10) crt_strength = 5;
    if (mouse_invert > 1) mouse_invert = 1;
    {
        string j;
        if (nvs_get_str("joykeys", j, sts)) CursorAsJoy = j == "arrows";
    }
    nvs_get_b  ("key_as_mouse",  KeyAsMouse,   sts);
    nvs_get_u8 ("joy_swap",      joy_swap,     sts);
    {
        string a;
        if (nvs_get_str("audio", a, sts)) audio_out = a == "hdmi" ? 1 : a == "analog" ? 2 : 0;
    }
    nvs_get_u8 ("volume",        volume,       sts);
    if (volume > 16) volume = 16;
    nvs_get_u8 ("audio_filter",  audio_filter, sts);
    if (audio_filter > 3) audio_filter = 0;
    nvs_get_u8 ("stereo_sep",    stereo_sep,   sts);
    if (stereo_sep > 100) stereo_sep = 100;
    nvs_get_u8 ("drive_sound",   drive_sound,  sts);
    if (drive_sound > 3) drive_sound = 0;
    nvs_get_u8 ("scanlines",     scanlines,    sts);
    if (scanlines > 2) scanlines = 0;
    nvs_get_u8 ("vga_colour",    vga_colour,   sts);
    if (vga_colour > 3) vga_colour = 0;
    {
        string m;
        if (nvs_get_str("machine", m, sts)) {
            machine = 0;
            for (int i = 0; i < MACHINE_COUNT; i++)
                if (strcasecmp(m.c_str(), kMachineKey[i]) == 0) machine = (uint8_t)i;
        }
    }
    nvs_get_u8 ("a600_chip",     a600_chip,    sts);
    if (a600_chip != 2) a600_chip = 1;
    nvs_get_u8 ("fast_ram",      fast_ram,     sts);
    if (fast_ram != 1 && fast_ram != 2 && fast_ram != 4) fast_ram = 0;
    nvs_get_u8 ("chip_bus",      chip_bus,     sts);
    if (chip_bus > 3) chip_bus = 1;
    nvs_get_u8 ("diag_cpu",      diag_cpu,     sts);
    if (diag_cpu > 1) diag_cpu = 0;
    {   // kick=<path on the card> (the two-chip build's), or rom:<built-in id>
        string k;
        if (nvs_get_str("kick", k, sts)) {
            if (k.compare(0, 4, "rom:") == 0) kick = k.substr(4);
            else { kick = "sd"; kick_file = k; }
        }
    }
    if (!nvs_get_str("df0",      df0,          sts)) df0.clear();
    nvs_get_b  ("df0_wp",        df0_wp,       sts);
    if (!nvs_get_str("hdf",      hdf,          sts)) hdf.clear();
    if (!nvs_get_str("hdf_raw",  hdf_raw,      sts)) hdf_raw.clear();
    if (!nvs_get_str("hdf2",     hdf2,         sts)) hdf2.clear();
    if (!nvs_get_str("hdf2_raw", hdf2_raw,     sts)) hdf2_raw.clear();
    if (!nvs_get_str("cd",       cd,           sts)) cd.clear();
    nvs_get_u8 ("df0_disk",      df0_disk,     sts);
    nvs_get_u8 ("floppy_speed",  floppy_speed, sts);
    if (floppy_speed != 1 && floppy_speed != 2 && floppy_speed != 8) floppy_speed = 4;
    nvs_get_b  ("warp_load",     warp_load,    sts);
    nvs_get_u8 ("persist_slot",  persist_slot, sts);
    if (persist_slot < 1 || persist_slot > 40) persist_slot = 1;
    nvs_get_u8 ("drives",        drives,       sts);
    if (drives > 4) drives = 0;
    nvs_get_u8 ("hdmi_vmode",    hdmi_vmode,   sts);
    nvs_get_u8 ("vga_vmode",     vga_vmode,    sts);
    nvs_get_u8 ("hpos",          hpos,         sts);
    if (hpos > 1) hpos = 0;
    nvs_get_b  ("vcentre",       vcentre,      sts);
    nvs_get_b  ("disk_led",      disk_led,     sts);
    nvs_get_b  ("frame_skip",    frame_skip,   sts);
    nvs_get_b  ("meter",         meter,        sts);
}

// ---- writing -------------------------------------------------------------------------
// Streams key=value lines straight to the file; the config is never built in one
// heap string.
struct NvsWriter {
    FIL *f = nullptr;
    bool ok = true;
    void write(const char *s, size_t n) {
        UINT bw;
        if (f_write(f, s, (UINT)n, &bw) != FR_OK || bw != n) ok = false;
    }
};
static void nvs_set_str(NvsWriter &buf, const char *name, const char *val) {
    buf.write(name, strlen(name));
    buf.write("=", 1);
    buf.write(val, strlen(val));
    buf.write("\n", 1);
}
static void nvs_set_i(NvsWriter &buf, const char *name, int val) {
    char t[16]; snprintf(t, sizeof(t), "%d", val);
    nvs_set_str(buf, name, t);
}
static void nvs_set_b(NvsWriter &buf, const char *name, bool val) {
    nvs_set_str(buf, name, val ? "on" : "off");
}

bool Config::save() {
    if (!loaded) {
        // Never overwrite a file this session could not read with defaults.
        FILINFO fi;
        if (f_stat(FRANK_INI, &fi) == FR_OK) return false;
    }
    const FRESULT md = f_mkdir(AMIGA_HOME);
    if (md != FR_OK && md != FR_EXIST) return false;
    static const char *tmp = FRANK_INI ".tmp";
    FIL f;
    if (f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    NvsWriter buf;
    buf.f = &f;
    buf.write("; frank-amiga settings (F12 writes this file)\n", 46);
    nvs_set_str(buf, "machine",     kMachineKey[machine < MACHINE_COUNT ? machine : 0]);
    nvs_set_str(buf, "kick",        kick == "sd" ? kick_file.c_str() : ("rom:" + kick).c_str());
    nvs_set_str(buf, "df0",         df0.c_str());
    nvs_set_b(buf, "df0_wp",        df0_wp);
    nvs_set_i(buf, "df0_disk",      df0_disk);
    nvs_set_i(buf, "drives",        drives);
    nvs_set_i(buf, "floppy_speed",  floppy_speed);
    nvs_set_b(buf, "warp_load",     warp_load);
    nvs_set_str(buf, "hdf",         hdf.c_str());
    nvs_set_str(buf, "hdf_raw",     hdf_raw.c_str());
    nvs_set_str(buf, "hdf2",        hdf2.c_str());
    nvs_set_str(buf, "hdf2_raw",    hdf2_raw.c_str());
    nvs_set_str(buf, "cd",          cd.c_str());
    nvs_set_i(buf, "a600_chip",     a600_chip);
    nvs_set_i(buf, "fast_ram",      fast_ram);
    nvs_set_i(buf, "chip_bus",      chip_bus);
    nvs_set_i(buf, "diag_cpu",      diag_cpu);
    nvs_set_str(buf, "audio",       audio_out == 1 ? "hdmi" : audio_out == 2 ? "analog" : "both");
    nvs_set_i(buf, "volume",        volume);
    nvs_set_i(buf, "audio_filter",  audio_filter);
    nvs_set_i(buf, "stereo_sep",    stereo_sep);
    nvs_set_i(buf, "drive_sound",   drive_sound);
    nvs_set_i(buf, "mouse_sens",    mouse_sens);
    nvs_set_i(buf, "mouse_invert",  mouse_invert);
    nvs_set_str(buf, "tv",          tv_ntsc ? "ntsc" : "pal");
    nvs_set_i(buf, "crt",           crt);
    nvs_set_i(buf, "crt_strength",  crt_strength);
    nvs_set_i(buf, "scanlines",     scanlines);
    nvs_set_i(buf, "vga_colour",    vga_colour);
    nvs_set_str(buf, "joykeys",     CursorAsJoy ? "arrows" : "off");
    nvs_set_i(buf, "joy_swap",      joy_swap);
    nvs_set_b(buf, "key_as_mouse",  KeyAsMouse);
    nvs_set_i(buf, "hdmi_vmode",    hdmi_vmode);
    nvs_set_i(buf, "vga_vmode",     vga_vmode);
    nvs_set_i(buf, "hpos",          hpos);
    nvs_set_b(buf, "vcentre",       vcentre);
    nvs_set_b(buf, "disk_led",      disk_led);
    nvs_set_b(buf, "frame_skip",    frame_skip);
    nvs_set_b(buf, "meter",         meter);
    nvs_set_i(buf, "persist_slot",  persist_slot);
    // f_sync before the rename, so a stalled card cannot leave a half-written file
    // under the real name.
    const FRESULT sy = buf.ok ? f_sync(&f) : FR_DISK_ERR;
    f_close(&f);
    if (!buf.ok || sy != FR_OK) { f_unlink(tmp); return false; }
    FRESULT rn = f_rename(tmp, FRANK_INI);
    if (rn == FR_EXIST) {
        f_unlink(FRANK_INI);
        rn = f_rename(tmp, FRANK_INI);
    }
    if (rn != FR_OK) return false;
    loaded = true;
    return true;
}

// ---- the unconfirmed video mode --------------------------------------------------------
#define VMODE_PENDING AMIGA_HOME "/vmode_pending.ini"

void Config::savePendingVideoMode() {
    FIL f;
    if (f_open(&f, VMODE_PENDING, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    NvsWriter buf;
    buf.f = &f;
    nvs_set_i(buf, "hdmi_vmode", hdmi_vmode);
    nvs_set_i(buf, "vga_vmode",  vga_vmode);
    f_close(&f);
}

bool Config::loadPendingVideoMode(uint8_t &hdmi_vm, uint8_t &vga_vm) {
    FIL f;
    if (f_open(&f, VMODE_PENDING, FA_READ) != FR_OK) return false;
    NvsLines sts;
    const bool ok = sts.read(&f);
    f_close(&f);
    if (!ok) return false;
    nvs_get_u8("hdmi_vmode", hdmi_vm, sts);
    nvs_get_u8("vga_vmode",  vga_vm,  sts);
    return true;
}

void Config::clearPendingVideoMode() { f_unlink(VMODE_PENDING); }
