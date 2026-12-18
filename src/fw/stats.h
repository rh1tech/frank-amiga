// frank-amiga (one chip): the performance meter and the drive icon, drawn into
// the framebuffer rows they sit on (stats.c) by the core's row_done hook.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "amiga.h"
#ifdef __cplusplus
extern "C" {
#endif
void stats_buffer(void *psram16k);                     // spare PSRAM for its line buffer
bool stats_active(void);                               // the meter is on (it reads the profile)
void stats_frame(uint32_t emu_us, bool skipped);       // after every emulated frame
void stats_row(void *ctx, int row, amiga_row_t *r);    // amiga_config_t.row_done
void stats_notice(const char *msg);                    // a line at the top centre for 1.5 s
#ifdef __cplusplus
}
#endif
