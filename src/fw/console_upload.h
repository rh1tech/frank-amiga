/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* True when a transfer started and the audio pacing needs restarting. */
bool console_upload(const char *args);

#ifdef __cplusplus
}
#endif
