// frank-amiga (one chip): keyboards, mice and pads into the Amiga.
//
// The devices are frank-sdk's (frank_input: USB host, PS/2, NES/SNES pads):
// keys arrive as HID usages, the mouse as counts, pads as FRANK_PAD_* bits.
// The key table is the two-chip build's (dual/master/src/usb_amiga.c).
//   F12  the settings, F11 the file browser (main.c opens them)
//   Win+H is the Help key (no Insert on small keyboards), Menu the right
//   Amiga key, GUI the Amiga keys
//   pad 1 -> the joystick in port 2 (games), pad 2 -> port 1; d-pad or
//   left stick, A (south) fire, B (east) the second button / CD32 blue
//   with Config::CursorAsJoy the arrows are port 2's joystick, Right Ctrl fire
//   Win+J toggles that, Win+M the keypad as the port 1 mouse (KeyAsMouse),
//   Win+F2 warp; the letter or F-key does not reach the Amiga (Win does: its
//   Amiga key), a notice at the top says what changed (pico-amiga's keys)
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "input.h"
#include <string.h>
#include "pico/stdlib.h"
#include "frank/input.h"
#include "amiga.h"
#include "app/Config.h"
#include "settings.h"
#include "stats.h"

static uint8_t hid2amiga[256];       // 0x80 | the Amiga raw key, 0 = none
#define A(hid, ami) hid2amiga[hid] = (uint8_t)((ami) | 0x80u)

static void table_init(void) {
    static const uint8_t letters[26] = {      /* a..z */
        0x20, 0x35, 0x33, 0x22, 0x12, 0x23, 0x24, 0x25, 0x17, 0x26, 0x27, 0x28,
        0x37, 0x36, 0x18, 0x19, 0x10, 0x13, 0x21, 0x14, 0x16, 0x34, 0x11, 0x32,
        0x15, 0x31,
    };
    for (int i = 0; i < 26; i++) A(0x04 + i, letters[i]);
    for (int i = 0; i < 9; i++) A(0x1E + i, 0x01 + i);   /* 1..9 */
    A(0x27, 0x0A);                                       /* 0 */
    A(0x28, 0x44); A(0x29, 0x45); A(0x2A, 0x41); A(0x2B, 0x42); A(0x2C, 0x40);
    A(0x2D, 0x0B); A(0x2E, 0x0C); A(0x2F, 0x1A); A(0x30, 0x1B); A(0x31, 0x0D);
    A(0x32, 0x2B); A(0x33, 0x29); A(0x34, 0x2A); A(0x35, 0x00); A(0x36, 0x38);
    A(0x37, 0x39); A(0x38, 0x3A); A(0x39, 0x62);
    for (int i = 0; i < 10; i++) A(0x3A + i, 0x50 + i);  /* F1..F10 */
    A(0x47, 0x5B); A(0x53, 0x5A);                        /* Scroll/Num -> ( ) */
    A(0x4C, 0x46);                                       /* Delete */
    A(0x4F, 0x4E); A(0x50, 0x4F); A(0x51, 0x4D); A(0x52, 0x4C);
    A(0x54, 0x5C); A(0x55, 0x5D); A(0x56, 0x4A); A(0x57, 0x5E); A(0x58, 0x43);
    static const uint8_t kp[10] = { 0x0F, 0x1D, 0x1E, 0x1F, 0x2D, 0x2E, 0x2F, 0x3D, 0x3E, 0x3F };
    for (int i = 0; i < 9; i++) A(0x59 + i, kp[1 + i]);  /* keypad 1..9 */
    A(0x62, kp[0]); A(0x63, 0x3C);                       /* keypad 0, . */
    A(0x64, 0x30);                                       /* non-US \ (<>) */
    A(0x65, 0x67);                                       /* Menu -> right Amiga */
    A(0xE0, 0x63); A(0xE4, 0x63);                        /* Ctrl */
    A(0xE1, 0x60); A(0xE5, 0x61);                        /* Shift L/R */
    A(0xE2, 0x64); A(0xE6, 0x65);                        /* Alt L/R */
    A(0xE3, 0x66); A(0xE7, 0x67);                        /* GUI -> Amiga L/R */
}

#define J_UP 1
#define J_DOWN 2
#define J_LEFT 4
#define J_RIGHT 8
#define J_FIRE 16
#define J_FIRE2 32

static bool kb_seen;
static bool reset_req;
static int menu_req;
static uint8_t held[256 / 8];          // HID usages the Amiga has down
static uint8_t key_joy;                // joystick bits the arrows hold (CursorAsJoy)
static uint8_t forced_joy[2];          // the console's
static int mouse_dx, mouse_dy;
static uint8_t mouse_btn;
static uint8_t inj_mouse_btn;
static bool menu_open;                 // keys go to input_ui_key

// The menu's key queue (HID usages, bit 8 = shift).
#define UIQ 16
static uint16_t uiq[UIQ];
static unsigned uiq_head, uiq_tail;
static bool shift_l, shift_r;
static bool gui_l, gui_r;              // Win: the hotkeys' modifier (input still the Amiga keys)
static bool help_down;                 // H went down with Win: the Amiga has Help down
static uint8_t kp_held[2];             // keypad keys down while KeyAsMouse (KP_*)
static uint8_t ui_held[256 / 8];       // HID usages down while a menu is open

void input_init(void) {
    table_init();
    frank_input_init();
}

void input_poll(void) { frank_input_poll(); }

bool input_reset_requested(void) { bool r = reset_req; reset_req = false; return r; }
void input_request_reset(void) { reset_req = true; }
bool input_keyboard_mounted(void) { return kb_seen; }

int input_menu_request(void) { int r = menu_req; menu_req = INPUT_MENU_NONE; return r; }

static uint8_t arrow_bit(uint8_t hid) {
    switch (hid) {
    case 0x52: return J_UP;
    case 0x51: return J_DOWN;
    case 0x50: return J_LEFT;
    case 0x4F: return J_RIGHT;
    case 0xE4: return J_FIRE;      /* Right Ctrl */
    case 0xE6: return J_FIRE2;     /* Right Alt */
    }
    return 0;
}

static void amiga_hid(uint8_t hid, bool down) {
    const uint8_t a = hid2amiga[hid];
    if (!a) return;
    const uint8_t bit = (uint8_t)(1u << (hid & 7));
    if (down == !!(held[hid >> 3] & bit)) return;
    if (down) held[hid >> 3] |= bit; else held[hid >> 3] &= (uint8_t)~bit;
    amiga_key(a & 0x7F, down);
}

// Keyboard as mouse (Config::KeyAsMouse, Win+M; pico-amiga's): the keypad
// drives the port 1 mouse - 8 2 4 6 and the diagonals 7 9 1 3 move it, faster
// the longer they are held; 0 and 5 are the left button, . and Enter the right
// one.  Such keys do not reach the Amiga while it is on.
enum { KP_1, KP_2, KP_3, KP_4, KP_5, KP_6, KP_7, KP_8, KP_9, KP_0, KP_DOT, KP_ENTER };
static int kp_index(uint8_t hid) {
    if (hid >= 0x59 && hid <= 0x61) return KP_1 + (hid - 0x59);
    if (hid == 0x62) return KP_0;
    if (hid == 0x63) return KP_DOT;
    if (hid == 0x58) return KP_ENTER;
    return -1;
}
static bool kp(int k) { return (kp_held[k >> 3] >> (k & 7)) & 1; }

static void keypad_mouse(int *dx, int *dy, bool *lmb, bool *rmb) {
    static uint8_t held_frames;                  // frames a direction has been held
    *dx = *dy = 0;
    *lmb = *rmb = false;
    if (!Config::KeyAsMouse) { held_frames = 0; return; }
    const int x = (kp(KP_6) || kp(KP_9) || kp(KP_3)) - (kp(KP_4) || kp(KP_7) || kp(KP_1));
    const int y = (kp(KP_2) || kp(KP_1) || kp(KP_3)) - (kp(KP_8) || kp(KP_7) || kp(KP_9));
    if (x || y) {
        // 1 count a frame at first (a lowres pixel: fine placing), 12 after ~1 s.
        const int speed = held_frames < 8 ? 1 : held_frames < 50 ? 1 + (held_frames - 8) / 4 : 12;
        if (held_frames < 255) held_frames++;
        *dx = x * speed;
        *dy = y * speed;
    } else {
        held_frames = 0;
    }
    *lmb = kp(KP_0) || kp(KP_5);
    *rmb = kp(KP_DOT) || kp(KP_ENTER);
}

static void key_event(uint8_t hid, bool down) {
    kb_seen = true;
    if (hid == 0xE1) shift_l = down;
    if (hid == 0xE5) shift_r = down;
    if (hid == 0xE3) gui_l = down;
    if (hid == 0xE7) gui_r = down;
    if (menu_open) {
        if (down) ui_held[hid >> 3] |= (uint8_t)(1u << (hid & 7));
        else      ui_held[hid >> 3] &= (uint8_t)~(1u << (hid & 7));
        if (down) {
            const unsigned next = (uiq_head + 1) % UIQ;
            if (next != uiq_tail) { uiq[uiq_head] = (uint16_t)(hid | ((shift_l || shift_r) ? 0x100 : 0)); uiq_head = next; }
        }
        return;
    }
    if (down && hid == 0x45) { menu_req = INPUT_MENU_SETTINGS; return; }   // F12
    if (down && hid == 0x44) { menu_req = INPUT_MENU_FILES; return; }      // F11
    if (hid == 0x45 || hid == 0x44) return;
    // Win+H: Help.  The Amiga keys Win put down go up first, so a program
    // sees Help alone; H's release ends it, Win or no Win.
    if (hid == 0x0B && (down ? (gui_l || gui_r) : help_down)) {
        if (down) { amiga_hid(0xE3, false); amiga_hid(0xE7, false); }
        help_down = down;
        amiga_key(0x5F, down);
        return;
    }
    // Win+J: keyboard as joystick, Win+M: the keypad as mouse, Win+F2: warp.
    if ((hid == 0x0D || hid == 0x10 || hid == 0x3B) && (gui_l || gui_r)) {
        if (!down) return;
        if (hid == 0x0D) {
            Config::CursorAsJoy = !Config::CursorAsJoy;
            key_joy = 0;
            stats_notice(Config::CursorAsJoy ? "Keyboard joystick on" : "Keyboard joystick off");
        } else if (hid == 0x10) {
            Config::KeyAsMouse = !Config::KeyAsMouse;
            kp_held[0] = kp_held[1] = 0;
            stats_notice(Config::KeyAsMouse ? "Keyboard mouse on" : "Keyboard mouse off");
        } else {
            settings_toggle_warp();
            stats_notice(Config::warp ? "Warp on" : "Warp off");
        }
        return;
    }
    if (Config::KeyAsMouse) {
        const int k = kp_index(hid);
        if (k >= 0) {
            if (down) kp_held[k >> 3] |= (uint8_t)(1u << (k & 7));
            else      kp_held[k >> 3] &= (uint8_t)~(1u << (k & 7));
            return;
        }
    }
    if (Config::CursorAsJoy) {
        const uint8_t b = arrow_bit(hid);
        if (b) {
            if (down) key_joy |= b; else key_joy &= (uint8_t)~b;
            return;
        }
    }
    amiga_hid(hid, down);
}

void input_inject_key(uint8_t hid, bool down) { key_event(hid, down); }

void input_inject_mouse(int dx, int dy, uint8_t buttons) {
    mouse_dx += dx;
    mouse_dy += dy;
    inj_mouse_btn = buttons;
}

void input_force_joy(int port, uint8_t bits) {
    if (port >= 0 && port < 2) forced_joy[port] = bits;
}

int input_ui_key(bool *shift) {
    frank_key_t ev;
    menu_open = true;
    while (frank_input_key(&ev)) key_event(ev.key, ev.down);
    if (uiq_tail == uiq_head) return -1;
    const uint16_t k = uiq[uiq_tail];
    uiq_tail = (uiq_tail + 1) % UIQ;
    if (shift) *shift = (k & 0x100) != 0;
    return k & 0xFF;
}

bool input_ui_held(uint8_t hid) { return ui_held[hid >> 3] & (1u << (hid & 7)); }

void input_release_all(void) {
    memset(ui_held, 0, sizeof ui_held);
    for (int h = 0; h < 256; h++)
        if (held[h >> 3] & (1u << (h & 7))) amiga_hid((uint8_t)h, false);
    key_joy = 0;
    kp_held[0] = kp_held[1] = 0;
    uiq_head = uiq_tail = 0;
    menu_open = false;
}

static uint8_t pad_bits(int n) {
    const uint32_t p = frank_input_pad(n);
    int8_t ax[4] = { 0, 0, 0, 0 };
    frank_input_pad_axes(n, ax);
    uint8_t b = 0;
    if ((p & FRANK_PAD_UP) || ax[1] < -64) b |= J_UP;
    if ((p & FRANK_PAD_DOWN) || ax[1] > 64) b |= J_DOWN;
    if ((p & FRANK_PAD_LEFT) || ax[0] < -64) b |= J_LEFT;
    if ((p & FRANK_PAD_RIGHT) || ax[0] > 64) b |= J_RIGHT;
    if (p & FRANK_PAD_SOUTH) b |= J_FIRE;
    if (p & FRANK_PAD_EAST) b |= J_FIRE2;
    return b;
}

void input_frame(void) {
    frank_key_t ev;
    while (frank_input_key(&ev)) key_event(ev.key, ev.down);

    int dx = 0, dy = 0, wheel = 0;
    uint8_t btn = 0;
    if (frank_input_mouse(&dx, &dy, &wheel, &btn)) {
        mouse_dx += dx * Config::mouse_sens / 256;
        // frank-sdk's Y is up = + (its first user's, Duke3D); the Amiga counts
        // down = +: inverted (the default) the pointer follows the mouse
        mouse_dy += (Config::mouse_invert ? -dy : dy) * Config::mouse_sens / 256;
        mouse_btn = btn;
    }
    int kx, ky;
    bool kl, kr;
    keypad_mouse(&kx, &ky, &kl, &kr);
    mouse_dx += kx;
    mouse_dy += ky;
    // The Amiga's counters are 8 bits: at most 127 counts a frame.
    int mx = mouse_dx < -127 ? -127 : mouse_dx > 127 ? 127 : mouse_dx;
    int my = mouse_dy < -127 ? -127 : mouse_dy > 127 ? 127 : mouse_dy;
    mouse_dx -= mx;
    mouse_dy -= my;
    const uint8_t b = mouse_btn | inj_mouse_btn;
    amiga_mouse(mx, my, (b & 1) || kl, (b & 2) || kr);

    // Port 2 (index 1): the first pad, the arrows, the console; port 1 the second pad.
    const int p2 = Config::joy_swap ? 1 : 0;
    uint8_t j1 = pad_bits(p2) | key_joy | forced_joy[1];
    uint8_t j0 = pad_bits(p2 ^ 1) | forced_joy[0];
    amiga_joystick(1, j1 & 0x0F, (j1 & J_FIRE) != 0);
    amiga_joystick(0, j0 & 0x0F, (j0 & J_FIRE) != 0);
    // The CD32 pad (port 2): red = fire, blue = the second button, the rest by
    // the pad's other buttons.
    const uint32_t p = frank_input_pad(p2);
    uint8_t cd = 0;
    if (j1 & J_FIRE) cd |= AMIGA_PAD_RED;
    if (j1 & J_FIRE2) cd |= AMIGA_PAD_BLUE;
    if (p & FRANK_PAD_WEST) cd |= AMIGA_PAD_GREEN;
    if (p & FRANK_PAD_NORTH) cd |= AMIGA_PAD_YELLOW;
    if (p & FRANK_PAD_START) cd |= AMIGA_PAD_PLAY;
    if (p & FRANK_PAD_L1) cd |= AMIGA_PAD_RWD;
    if (p & FRANK_PAD_R1) cd |= AMIGA_PAD_FFW;
    amiga_cd32_pad(cd);
}
