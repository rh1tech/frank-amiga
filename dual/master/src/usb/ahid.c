/*
 * frank-amiga, two chips — master: the usbhid.h calls this firmware makes,
 * on frank-sdk's frank_input (USB through the Next's hub, keyboards, mice,
 * HID and XInput pads). Replaces the copied TinyUSB host drivers (hid_app.c,
 * xinput_host.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ahid.h"

#include <string.h>

#include "frank/input.h"

static uint8_t mods;
static uint8_t held[6];
static int16_t mdx, mdy;
static int8_t mwheel;
static uint8_t mbuttons;
static int mouse_moved;
static bool kbd_seen, mouse_seen;

void ahid_init(void) { frank_input_init(); }

/* frank_input_poll(), and the mouse's motion gathered for ahid_get_mouse_state() */
void ahid_task(void) {
    frank_input_poll();
    int dx, dy, wh;
    uint8_t b;
    if (frank_input_mouse(&dx, &dy, &wh, &b)) {
        mdx += (int16_t)dx;
        mdy -= (int16_t)dy;      /* frank-sdk: up is +, the Amiga: down */
        mwheel += (int8_t)wh;
        mbuttons = b;
        mouse_moved = 1;
        mouse_seen = true;
    }
}

int ahid_keyboard_connected(void) { return kbd_seen; }
int ahid_mouse_connected(void) { return mouse_seen; }

int ahid_get_key_action(uint8_t *keycode, int *down) {
    frank_key_t ev;
    if (!frank_input_key(&ev)) return 0;
    kbd_seen = true;
    mods = ev.modifiers;
    if (ev.down) {
        for (int i = 0; i < 6; i++) if (!held[i]) { held[i] = ev.key; break; }
    } else {
        for (int i = 0; i < 6; i++) if (held[i] == ev.key) held[i] = 0;
    }
    *keycode = ev.key;
    *down = ev.down;
    return 1;
}

void ahid_get_keyboard_state(ahid_keyboard_state_t *state) {
    memcpy(state->keycode, held, sizeof held);
    state->modifier = mods;
    state->has_key = 0;
}

void ahid_get_mouse_state(ahid_mouse_state_t *state) {
    state->dx = mdx;
    state->dy = mdy;
    state->wheel = mwheel;
    state->buttons = mbuttons;
    state->has_motion = mouse_moved;
    mdx = mdy = 0;
    mwheel = 0;
    mouse_moved = 0;
}

int ahid_gamepad_connected_idx(int idx) {
    return idx == 0 ? frank_input_pad_connected() || frank_input_pad(0) : frank_input_pad(idx) != 0;
}
int ahid_gamepad_connected(void) { return ahid_gamepad_connected_idx(0); }

void ahid_get_gamepad_state_idx(int idx, ahid_gamepad_state_t *state) {
    const uint32_t p = frank_input_pad(idx);
    int8_t ax[4] = { 0, 0, 0, 0 };
    frank_input_pad_axes(idx, ax);
    state->axis_x = ax[0];
    state->axis_y = ax[1];
    state->dpad = (uint8_t)((p & FRANK_PAD_UP ? 1 : 0) | (p & FRANK_PAD_DOWN ? 2 : 0) |
                            (p & FRANK_PAD_LEFT ? 4 : 0) | (p & FRANK_PAD_RIGHT ? 8 : 0));
    state->buttons = (uint16_t)((p & FRANK_PAD_SOUTH ? 0x01 : 0) | (p & FRANK_PAD_EAST ? 0x02 : 0) |
                                (p & FRANK_PAD_WEST ? 0x04 : 0) | (p & FRANK_PAD_NORTH ? 0x08 : 0) |
                                (p & FRANK_PAD_L1 ? 0x10 : 0) | (p & FRANK_PAD_R1 ? 0x20 : 0) |
                                (p & FRANK_PAD_START ? 0x40 : 0) | (p & FRANK_PAD_SELECT ? 0x80 : 0));
    state->connected = ahid_gamepad_connected_idx(idx);
}
void ahid_get_gamepad_state(ahid_gamepad_state_t *state) { ahid_get_gamepad_state_idx(0, state); }
