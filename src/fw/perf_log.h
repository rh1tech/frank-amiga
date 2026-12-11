// The "PERF" line on the console (perf_log.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern bool perf_log_on;                              // console `perf on|off`
void perf_log_frame(uint32_t emu_us, bool skipped);   // skipped: the frame was not drawn
void perf_log_throttle(unsigned t8);                  // the fast RAM throttle this frame
#ifdef __cplusplus
}
#endif
