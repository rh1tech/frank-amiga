// frank-amiga (one chip): what main.c shares with the rest of the firmware.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "amiga.h"
#ifdef __cplusplus
extern "C" {
#endif

// The framebuffer the scan-out shows (AMIGA_FB_H rows).
amiga_row_t *fw_framebuffer(void);
// The PSRAM block the Amiga's memory lives in (chip RAM at its start).
uint8_t *fw_chip_ram(void);
// One pass of what must go on while the Amiga is stopped (a menu waiting for
// a key, a long card job): the input, the console, the watchdog.
void fw_service(void);
// The card is mounted.
bool fw_card(void);
bool fw_card_remount(void);
// Frames emulated per second over the last second (x10), and the last
// frame's emulation time in microseconds.
uint32_t fw_fps10(void);
uint32_t fw_emu_us(void);

#ifdef __cplusplus
}
#endif
