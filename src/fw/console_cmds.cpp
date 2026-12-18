// frank-amiga (one chip): the bench console's commands (~C name args~ on
// frank-sdk's console), to drive the board with nobody at it: keys, mouse and
// joystick into the Amiga, disks, Kickstarts, the machine, the menus, files
// onto the card, and where the time goes.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "console_cmds.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "pico/stdlib.h"
#include "frank/platform.h"
#include "ff.h"
#include "amiga.h"
#include "app/Config.h"
#include "audio_out.h"
#include "console_upload.h"
#include "fw_main.h"
#include "input.h"
#include "flux.h"
#include "frank/psram.h"
#include "machine.h"
#include "menu.h"
#include "perf_log.h"
#include "settings.h"
#include "snapshot.h"
#include "video.h"

// ---- timed key events: a tap is down, 100 ms, up, 50 ms (a typist's pace) ----
#define KQ 128
static struct { uint8_t hid; bool down; uint16_t gap_ms; } kq[KQ];
static unsigned kq_head, kq_tail;
static uint32_t kq_due;

static bool kq_push(uint8_t hid, bool down, uint16_t gap_ms) {
    const unsigned next = (kq_head + 1) % KQ;
    if (next == kq_tail) return false;
    kq[kq_head].hid = hid;
    kq[kq_head].down = down;
    kq[kq_head].gap_ms = gap_ms;
    kq_head = next;
    return true;
}

void console_cmds_tick(void) {
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    while (kq_tail != kq_head && (int32_t)(now - kq_due) >= 0) {
        input_inject_key(kq[kq_tail].hid, kq[kq_tail].down);
        kq_due = now + kq[kq_tail].gap_ms;
        kq_tail = (kq_tail + 1) % KQ;
    }
}

static const struct { const char *name; uint8_t usage; } key_names[] = {
    {"enter", 0x28}, {"return", 0x28}, {"esc", 0x29}, {"bksp", 0x2A}, {"tab", 0x2B}, {"space", 0x2C},
    {"minus", 0x2D}, {"equals", 0x2E}, {"lbracket", 0x2F}, {"rbracket", 0x30}, {"backslash", 0x31},
    {"semicolon", 0x33}, {"quote", 0x34}, {"grave", 0x35}, {"comma", 0x36}, {"period", 0x37},
    {"slash", 0x38}, {"caps", 0x39}, {"ins", 0x49}, {"help", 0x49}, {"home", 0x4A}, {"pgup", 0x4B},
    {"del", 0x4C}, {"end", 0x4D}, {"pgdn", 0x4E}, {"right", 0x4F}, {"left", 0x50}, {"down", 0x51},
    {"up", 0x52}, {"lctrl", 0xE0}, {"lshift", 0xE1}, {"lalt", 0xE2}, {"lamiga", 0xE3}, {"rctrl", 0xE4},
    {"rshift", 0xE5}, {"ralt", 0xE6}, {"ramiga", 0xE7}, {"ctrl", 0xE0}, {"shift", 0xE1}, {"alt", 0xE2},
};

static int key_usage(const char *name) {
    if (name[1] == 0) {
        if (name[0] >= 'a' && name[0] <= 'z') return 0x04 + name[0] - 'a';
        if (name[0] >= '1' && name[0] <= '9') return 0x1E + name[0] - '1';
        if (name[0] == '0') return 0x27;
    }
    if (name[0] == 'f' && name[1] >= '1' && name[1] <= '9') {
        const int n = atoi(name + 1);
        if (n >= 1 && n <= 12) return 0x3A + n - 1;
    }
    for (unsigned i = 0; i < sizeof(key_names) / sizeof(key_names[0]); i++)
        if (!strcmp(name, key_names[i].name)) return key_names[i].usage;
    return -1;
}

static void cmd_key(const char *a) {
    char buf[200];
    snprintf(buf, sizeof(buf), "%s", a);
    int sent = 0;
    for (char *tok = strtok(buf, " "); tok; tok = strtok(NULL, " ")) {
        int mode = 0;   // 0 tap, 1 hold, -1 release
        if (*tok == '+') { mode = 1; tok++; }
        else if (*tok == '-') { mode = -1; tok++; }
        int times = 1;
        char *star = strchr(tok, '*');
        if (star) { *star = 0; times = atoi(star + 1); }
        const int u = key_usage(tok);
        if (u < 0) { printf("key: unknown key '%s'\n", tok); return; }
        for (int i = 0; i < times; i++) {
            if (mode >= 0 && !kq_push((uint8_t)u, true, mode ? 50 : 100)) break;
            if (mode <= 0 && !kq_push((uint8_t)u, false, 50)) break;
            sent++;
        }
    }
    printf("key: %d queued\n", sent);
}

// ASCII to a HID usage (US layout), with shift.
static int ascii_usage(char c, bool *shift) {
    static const char *const sh = "!@#$%^&*()";
    *shift = false;
    if (c >= 'a' && c <= 'z') return 0x04 + c - 'a';
    if (c >= 'A' && c <= 'Z') { *shift = true; return 0x04 + c - 'A'; }
    if (c >= '1' && c <= '9') return 0x1E + c - '1';
    if (c == '0') return 0x27;
    const char *p = strchr(sh, c);
    if (p && c) { *shift = true; return 0x1E + (int)(p - sh); }
    switch (c) {
    case ' ': return 0x2C; case '\n': return 0x28; case '-': return 0x2D; case '=': return 0x2E;
    case '.': return 0x37; case ',': return 0x36; case '/': return 0x38; case ';': return 0x33;
    case ':': *shift = true; return 0x33; case '"': *shift = true; return 0x34; case '\'': return 0x34;
    case '_': *shift = true; return 0x2D; case '+': *shift = true; return 0x2E;
    case '?': *shift = true; return 0x38; case '<': *shift = true; return 0x36; case '>': *shift = true; return 0x37;
    }
    return -1;
}

static void cmd_type(const char *a) {
    int n = 0;
    for (const char *p = a; *p; p++) {
        char c = *p;
        if (c == '\\' && p[1] == 'n') { c = '\n'; p++; }
        bool shift;
        const int u = ascii_usage(c, &shift);
        if (u < 0) continue;
        if (shift) kq_push(0xE1, true, 20);
        kq_push((uint8_t)u, true, 100);
        kq_push((uint8_t)u, false, shift ? 20 : 50);
        if (shift) kq_push(0xE1, false, 50);
        n++;
    }
    printf("type: %d keys queued\n", n);
}

static void cmd_mouse(const char *a) {
    int dx = 0, dy = 0, b = 0;
    sscanf(a, "%d %d %d", &dx, &dy, &b);
    input_inject_mouse(dx, dy, (uint8_t)b);
    printf("mouse %d %d %d\n", dx, dy, b);
}

static void cmd_joy(const char *a) {
    int port = 1, bits = 0;
    sscanf(a, "%d %d", &port, &bits);
    input_force_joy(port, (uint8_t)bits);
    printf("joy port %d bits %d\n", port, bits);
}

static void cmd_df(int drive, const char *a) {
    while (*a == ' ') a++;
    if (!*a || !strcmp(a, "none")) {
        machine_eject(drive);
        if (drive == 0) Config::df0.clear();
        printf("df%d: ejected\n", drive);
        return;
    }
    const bool ok = machine_insert(drive, a, false);
    if (ok && drive == 0) Config::df0 = a;
    printf("df%d: %s %s\n", drive, a, ok ? "inserted" : "FAILED");
}
static void cmd_df0(const char *a) { cmd_df(0, a); }
static void cmd_df1(const char *a) { cmd_df(1, a); }
static void cmd_df2(const char *a) { cmd_df(2, a); }
static void cmd_df3(const char *a) { cmd_df(3, a); }

// boot PATH [PATH1]: every drive emptied, the disk into DF0 (and one into DF1,
// two drives connected), a cold start.
// Words of a command line: "quoted" (paths with spaces) or up to a space.
static int words(const char *a, char out[][160], int max) {
    int n = 0;
    while (*a && n < max) {
        while (*a == ' ') a++;
        if (!*a) break;
        const char end = *a == '"' ? '"' : ' ';
        if (end == '"') a++;
        int k = 0;
        while (*a && *a != end) { if (k < 159) out[n][k++] = *a; a++; }
        out[n++][k] = 0;
        if (*a) a++;
    }
    return n;
}

static void cmd_boot(const char *a) {
    char w[2][160] = { "", "" };
    words(a, w, 2);
    const char *p0 = w[0], *p1 = w[1];
    for (int d = 0; d < 4; d++) machine_eject(d);
    bool ok = true;
    Config::drives = p1[0] ? 2 : 0;
    machine_apply_drives();
    if (p0[0]) {
        ok = machine_insert(0, p0, false);
        if (ok) Config::df0 = p0;
    }
    if (p1[0]) ok = machine_insert(1, p1, false) && ok;
    machine_apply_kickstart();
    printf("boot: %s %s %s\n", p0[0] ? p0 : "(no disk)", p1, ok ? "ok" : "FAILED");
}

static void cmd_kick(const char *a) {
    while (*a == ' ') a++;
    char w[1][160] = { "" };
    if (*a == '"') { words(a, w, 1); a = w[0]; }   // "quoted", as boot's paths
    if (!strncmp(a, "rom:", 4)) Config::kick = a + 4;
    else { Config::kick = "sd"; Config::kick_file = a; }
    const bool ok = machine_apply_kickstart();
    printf("kick: %s %s\n", machine_rom_name(), ok ? "ok" : "FAILED");
}

static void cmd_machine(const char *a) {
    while (*a == ' ') a++;
    for (int m = 0; m < MACHINE_COUNT; m++) {
        if (!strcasecmp(a, machine_model_name(m))) {
            Config::machine = (uint8_t)m;
            const bool ok = machine_apply_kickstart();
            printf("machine: %s, %s %s\n", machine_name(), machine_rom_name(), ok ? "ok" : "FAILED");
            return;
        }
    }
    printf("machine: A500 A500+ A600 A1200 CD32 (now %s)\n", machine_name());
}

static void cmd_reset(const char *a) {
    if (strstr(a, "hard")) machine_apply_kickstart();
    else input_request_reset();
    printf("reset\n");
}

static void cmd_stat(const char *a) {
    amiga_status_t st;
    amiga_get_status(&st);
    const uint32_t f = fw_fps10();
    printf("fps %u.%u emu %u us | %s %s | pc %06x frame %u instr %u | video mode %d frames %u | audio %s\n",
           (unsigned)(f / 10), (unsigned)(f % 10), (unsigned)fw_emu_us(), machine_name(), machine_rom_name(),
           (unsigned)st.pc, (unsigned)st.frame, (unsigned)st.instr, video_mode(), (unsigned)video_frames(),
           audio_out_name());
    for (int d = 0; d < 4; d++)
        if (machine_disk(d)[0]) printf("df%d: %s%s\n", d, machine_disk(d), machine_disk_ro(d) ? " (ro)" : "");
    if (machine_hdf(0)[0]) printf("hd0: %s\n", machine_hdf(0));
    amiga_floppy_t fl;
    amiga_floppy_status(&fl);
    printf("floppy: df%d cyl %u side %u sector %u motor %d dma %u idle %u | dmacon %04x intena %04x intreq %04x\n",
           fl.drive, fl.cyl, fl.side, fl.sector, fl.motor, fl.dma, (unsigned)fl.idle, st.dmacon, st.intena, st.intreq);
}

static void cmd_perf(const char *a) {
    perf_log_on = !strstr(a, "off");
    printf("perf %s\n", perf_log_on ? "on" : "off");
}

static void cmd_menu(const char *a) {
    menu_request(strstr(a, "file") ? MENU_FILES : MENU_SETTINGS);
    printf("menu requested\n");
}

static void cmd_ls(const char *a) {
    while (*a == ' ') a++;
    FFDIR d;
    FILINFO fi;
    if (f_opendir(&d, *a ? a : AMIGA_HOME) != FR_OK) { printf("ls: cannot open %s\n", a); return; }
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0])
        printf("%s%s %lu\n", fi.fname, (fi.fattrib & AM_DIR) ? "/" : "", (unsigned long)fi.fsize);
    f_closedir(&d);
}

static void cmd_upload(const char *a) { console_upload(a); }

static void cmd_flux(const char *a) {
    int d = 0, t = 0;
    sscanf(a, "%d %d", &d, &t);
    static uint16_t buf[AMIGA_TRACK_MAX_WORDS] FRANK_PSRAM_BSS;
    flux_probe(d, t, buf, AMIGA_TRACK_MAX_WORDS);
}

// peek ADDR [WORDS]: the Amiga's memory as the CPU reads it (bench: what a loop waits on).
extern "C" unsigned int m68k_read_memory_16(unsigned int address);
static void cmd_peek(const char *a) {
    unsigned addr = 0, n = 8;
    sscanf(a, "%x %u", &addr, &n);
    if (n > 64) n = 64;
    printf("%06x:", addr & ~1u);
    for (unsigned i = 0; i < n; i++) printf(" %04x", m68k_read_memory_16((addr & ~1u) + 2 * i) & 0xFFFF);
    printf("\n");
}

// regs: the 68000's registers between frames, the copper and display (bench: what a loop waits on).
#include "m68k.h"
static void cmd_regs(const char *a) {
    (void)a;
    amiga_status_t st;
    amiga_get_status(&st);
    printf("cop_pc %06lx bplcon0 %04x fmode %04x dma_lines %u blits %lu\n", (unsigned long)st.cop_pc, st.bplcon0,
           st.fmode, st.dma_lines, (unsigned long)st.blits);
    for (int i = 0; i < 8; i++) printf("d%d %08x%s", i, m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_D0 + i)), i == 7 ? "\n" : " ");
    for (int i = 0; i < 8; i++) printf("a%d %08x%s", i, m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_A0 + i)), i == 7 ? "\n" : " ");
    printf("pc %08x sr %04x usp %08x isp %08x\n", m68k_get_reg(NULL, M68K_REG_PC), m68k_get_reg(NULL, M68K_REG_SR),
           m68k_get_reg(NULL, M68K_REG_USP), m68k_get_reg(NULL, M68K_REG_ISP));
}

// meter on|off: the performance meter for this session (the ini keeps its setting).
static void cmd_meter(const char *a) {
    Config::meter = a && !strncmp(a, "on", 2);
    printf("meter %s\n", Config::meter ? "on" : "off");
}

// find START END WORD...: where in the Amiga's memory the words occur (bench: who writes a variable).
static void cmd_find(const char *a) {
    unsigned st = 0, en = 0, w[8], n = 0, hits = 0;
    int used = 0;
    if (sscanf(a, "%x %x%n", &st, &en, &used) < 2) return;
    a += used;
    while (n < 8 && sscanf(a, "%x%n", &w[n], &used) == 1) { a += used; n++; }
    for (unsigned p = st & ~1u; n && p + 2 * n <= en && hits < 40; p += 2) {
        unsigned k = 0;
        while (k < n && (m68k_read_memory_16(p + 2 * k) & 0xFFFF) == w[k]) k++;
        if (k == n) { printf("%06x ", p); hits++; }
        if ((p & 0xFFFF) == 0) frank_watchdog_feed();
    }
    printf("\n%u hits\n", hits);
}

// piodbg: the PIO scan-out's state (bench: a PIO HDMI picture that does not come)
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/structs/io_bank0.h"
#include "hardware/structs/pads_bank0.h"
#include "board_pins.h"
static void cmd_piodbg(const char *a) {
    PIO p = VIDEO_PIO_BLOCK;
    printf("pio%u ctrl %08lx fdebug %08lx flevel %08lx sm0 pc %u sm1 pc %u\n", (unsigned)pio_get_index(p),
           (unsigned long)p->ctrl, (unsigned long)p->fdebug, (unsigned long)p->flevel,
           (unsigned)pio_sm_get_pc(p, 0), (unsigned)pio_sm_get_pc(p, 1));
    for (int sm = 0; sm < 2; sm++)
        printf("sm%d clkdiv %08lx execctrl %08lx shiftctrl %08lx pinctrl %08lx instr %04lx\n", sm,
               (unsigned long)p->sm[sm].clkdiv, (unsigned long)p->sm[sm].execctrl, (unsigned long)p->sm[sm].shiftctrl,
               (unsigned long)p->sm[sm].pinctrl, (unsigned long)p->sm[sm].instr);
    printf("gpiobase %lu\n", (unsigned long)p->gpiobase);
    {
        const uint32_t *lut = (const uint32_t *)0x20000000u;   // the PIO scan-out's entry window
        for (int e = 0; e < 4; e++)
            printf("entry %d: %08lx %08lx %08lx %08lx\n", e, (unsigned long)lut[e * 4], (unsigned long)lut[e * 4 + 1],
                   (unsigned long)lut[e * 4 + 2], (unsigned long)lut[e * 4 + 3]);
    }
    {   // how often each display pin is high, over 4096 looks (out to the pad / in from it)
        unsigned out[8] = { 0 }, in[8] = { 0 };
        for (int i = 0; i < 4096; i++)
            for (int k = 0; k < 8; k++) {
                const uint32_t st = io_bank0_hw->io[FRANK_VIDEO_HDMI_BASE + k].status;
                out[k] += (st >> 9) & 1; in[k] += (st >> 17) & 1;
            }
        for (int k = 0; k < 8; k++) printf("gpio%d high: out %u in %u of 4096\n", FRANK_VIDEO_HDMI_BASE + k, out[k], in[k]);
    }
    for (int c = 0; c < 4; c++)
        printf("dma%d ctrl %08lx read %08lx write %08lx count %lu\n", c, (unsigned long)dma_hw->ch[c].ctrl_trig,
               (unsigned long)dma_hw->ch[c].read_addr, (unsigned long)dma_hw->ch[c].write_addr,
               (unsigned long)dma_hw->ch[c].transfer_count);
    for (int g = FRANK_VIDEO_HDMI_BASE; g < FRANK_VIDEO_HDMI_BASE + 8; g++)
        printf("gpio%d func %u status %08lx pad %08lx\n", g, (unsigned)gpio_get_function((uint)g),
               (unsigned long)io_bank0_hw->io[g].status, (unsigned long)pads_bank0_hw->io[g]);
}

static void cmd_prof1(const char *a) {
    const unsigned us = (unsigned)strtoul(a, NULL, 0);
    frank_prof_start_core1(us ? us : 200);
}

static void cmd_mv(const char *a) {
    char from[128], to[128];
    if (sscanf(a, "%127s %127s", from, to) != 2) { printf("mv FROM TO\n"); return; }
    const FRESULT r = f_rename(from, to);
    printf("mv %s %s: %s (%d)\n", from, to, r == FR_OK ? "ok" : "FAILED", (int)r);
}

static void cmd_cat(const char *a) {
    while (*a == ' ') a++;
    FIL f;
    if (f_open(&f, a, FA_READ) != FR_OK) { printf("cat: cannot open %s\n", a); return; }
    char buf[129];
    UINT n;
    while (f_read(&f, buf, 128, &n) == FR_OK && n) { buf[n] = 0; printf("%s", buf); }
    f_close(&f);
    printf("\n");
}

static void cmd_save(const char *a) { printf("save: %s\n", settings_save() ? "ok" : "FAILED"); }

static void cmd_state(const char *a) {
    char op[8] = "";
    int slot = Config::persist_slot;
    sscanf(a, "%7s %d", op, &slot);
    const std::string p = Snap::slotPath(slot);
    if (!strcmp(op, "save")) {
        printf("state save %s: %s\n", p.c_str(), Snap::save(p, Snap::defaultName()) ? "ok" : "FAILED");
    } else if (!strcmp(op, "load")) {
        std::string err, warn;
        const bool ok = Snap::load(p, err, warn);
        printf("state load %s: %s %s %s\n", p.c_str(), ok ? "ok" : "FAILED", err.c_str(), warn.c_str());
    } else printf("state save|load [slot]\n");
}

void console_cmd(const char *line) {
    printf("unknown command: %s (try ~C help~)\n", line);
}

void console_cmds_init(void) {
    frank_console_add("key", cmd_key, "KEY...: keystrokes (f12, down*3, enter, +lshift, -lshift; a-z 0-9 esc space help...)");
    frank_console_add("type", cmd_type, "TEXT: typed into the Amiga (\\n = Return)");
    frank_console_add("mouse", cmd_mouse, "DX DY [BUTTONS]: mouse move, buttons bit 0 left, 1 right");
    frank_console_add("joy", cmd_joy, "PORT BITS: hold the joystick (1 up 2 down 4 left 8 right 16 fire; 0 lets go)");
    frank_console_add("df0", cmd_df0, "PATH|none: a disk into DF0");
    frank_console_add("df1", cmd_df1, "PATH|none: a disk into DF1");
    frank_console_add("df2", cmd_df2, "PATH|none: a disk into DF2");
    frank_console_add("df3", cmd_df3, "PATH|none: a disk into DF3");
    frank_console_add("boot", cmd_boot, "[PATH [DF1 PATH]]: drives emptied, the disks in, a cold start (\"quote\" paths with spaces)");
    frank_console_add("kick", cmd_kick, "PATH|rom:ID: another Kickstart, a cold start");
    frank_console_add("machine", cmd_machine, "A500|A500+|A600|A1200|CD32: the model, a cold start");
    frank_console_add("reset", cmd_reset, "[hard]: Ctrl-Amiga-Amiga, or a cold start");
    frank_console_add("stat", cmd_stat, "fps, the machine, the CPU's PC, the drives");
    frank_console_add("perf", cmd_perf, "on|off: the PERF line every second (where the frame time goes)");
    frank_console_add("menu", cmd_menu, "settings|files: open a menu");
    frank_console_add("ls", cmd_ls, "[PATH]: a folder of the card");
    frank_console_add("upload", cmd_upload, "SIZE CRC32 /PATH: checked serial upload (tools/upload.py)");
    frank_console_add("flux", cmd_flux, "DRIVE TRACK: an IPF/SCP track decoded: length, sync words");
    frank_console_add("peek", cmd_peek, "HEXADDR [WORDS]: the Amiga's memory, as its CPU reads it");
    frank_console_add("meter", cmd_meter, "on|off: the performance meter, this session only");
    frank_console_add("find", cmd_find, "HEXSTART HEXEND HEXWORD...: where the words are in the Amiga's memory");
    frank_console_add("regs", cmd_regs, "the 68000's registers");
    frank_console_add("piodbg", cmd_piodbg, "the video PIO, its DMA and pins");
    frank_console_add("prof1", cmd_prof1, "[us] sample core 1's PC (PROF BEGIN..PROF END)");
    frank_console_add("mv", cmd_mv, "FROM TO: rename a file or folder on the card");
    frank_console_add("cat", cmd_cat, "PATH: a text file of the card");
    frank_console_add("save", cmd_save, "write the settings to /amiga/frank-amiga.ini");
    frank_console_add("state", cmd_state, "save|load [SLOT]: a snapshot in /amiga/snapshots");
}
