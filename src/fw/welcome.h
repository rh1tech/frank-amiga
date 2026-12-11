// frank-amiga (one chip): the power-on screen (ui/welcome.c).
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
void welcome_show(bool card);                              // ~5 s, any key cuts it short
void __attribute__((noreturn)) welcome_no_rom(bool card);  // no Kickstart: says so, stays
#ifdef __cplusplus
}
#endif
