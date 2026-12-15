// Keyboards, mice and pads -> the Amiga (input.c), through frank-sdk's frank_input.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

void input_init(void);               // frank_input_init + the key table
void input_poll(void);               // call often (several times per frame)
void input_frame(void);              // once per frame: keys, joystick and mouse into the Amiga
bool input_reset_requested(void);    // the menu or the console asked for a reset since the last call
void input_request_reset(void);
bool input_keyboard_mounted(void);   // a key was seen (USB or PS/2)

// The menus read the keyboard themselves while the Amiga is stopped: the next
// key pressed (a HID usage, with *shift), or -1. Console-injected keys come
// here too.
int  input_ui_key(bool *shift);
// A key (HID usage) held now, while a menu reads the keys (input_ui_key)
bool input_ui_held(uint8_t hid);
// Keys released after a menu: the Amiga sees every held key let go.
void input_release_all(void);

// The console (bench): a key's HID usage pressed / released (into the menus
// while one is open, the Amiga otherwise); a mouse move and buttons; the
// joystick held in an Amiga port (0 or 1) with bits 1 up 2 down 4 left 8 right
// 16 fire, 0 releases it.
void input_inject_key(uint8_t hid, bool down);
void input_inject_mouse(int dx, int dy, uint8_t buttons);
void input_force_joy(int port, uint8_t bits);

// What the menu hotkeys asked for (F12 settings, F11 files), 0 none.
enum { INPUT_MENU_NONE = 0, INPUT_MENU_SETTINGS, INPUT_MENU_FILES };
int input_menu_request(void);

#ifdef __cplusplus
}
#endif
