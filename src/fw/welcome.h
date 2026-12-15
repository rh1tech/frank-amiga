// frank-amiga (one chip): the power-on screen (ui/welcome.c).
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
void welcome_show(bool card);                              // ~5 s, any key cuts it short
// No Kickstart: says what is missing and offers AROS when it is built in (aros);
// back after ~1 s or a key, WELCOME_START_AROS when the user chose it.
enum { WELCOME_RETRY, WELCOME_START_AROS };
int welcome_error(bool card, bool aros);
void welcome_error_done(void);                            // a Kickstart now: the screen goes
#ifdef __cplusplus
}
#endif
