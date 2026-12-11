// frank-amiga (one chip): flux and bit-cell disk images (IPF, SCP) in the drives,
// through the decoders the two builds share (src/flux).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "amiga.h"
#ifdef __cplusplus
extern "C" {
#endif
bool flux_is_image(const char *path);                    // .ipf or .scp
// Open the image for drive `d`; fills *disk (amiga_disk_t.mfm, read-only).
bool flux_open(int d, const char *path, amiga_disk_t *disk);
void flux_close(int d);
void flux_probe(int d, int track, uint16_t *buf, uint32_t max);   // the console's `flux`
#ifdef __cplusplus
}
#endif
