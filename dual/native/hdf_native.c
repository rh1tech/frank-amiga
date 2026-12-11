// Native backend of the emulated IDE drive (omega/Gayle.c): the hard-disk
// image named by OMEGA_HDF, a raw RDB image of 512-byte sectors. It is
// opened read-write (read-only if that fails: writes then report an error
// to the Amiga); without OMEGA_HDF there is no drive.

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "Gayle.h"

static int hdf_fd = -1;
static uint32_t hdf_sectors;
static int hdf_opened;
static uint8_t hdf_buffer[512];

static void hdf_open(void) {
    hdf_opened = 1;
    const char *path = getenv("OMEGA_HDF");
    if (!path || !*path)
        return;
    hdf_fd = open(path, O_RDWR);
    if (hdf_fd < 0)
        hdf_fd = open(path, O_RDONLY);
    if (hdf_fd < 0) {
        printf("  HDF: cannot open %s\n", path);
        return;
    }
    const off_t size = lseek(hdf_fd, 0, SEEK_END);
    if (size < 512) {
        printf("  HDF: %s is too small\n", path);
        close(hdf_fd);
        hdf_fd = -1;
        return;
    }
    hdf_sectors = (uint32_t)(size / 512);
    printf("  HDF: %s, %u sectors (%u MB)\n", path, hdf_sectors,
           hdf_sectors / 2048u);
}

uint32_t gayleDiskSectors(void) {
    if (!hdf_opened)
        hdf_open();
    return hdf_sectors;
}

uint8_t *gayleDiskBuffer(void) {
    return hdf_buffer;
}

int gayleDiskRead(uint32_t lba, uint8_t *buffer) {
    if (hdf_fd < 0 || lba >= hdf_sectors)
        return -1;
    {   // OMEGA_HDF_TRACE: the reads, with a count
        static long n;
        if (getenv("OMEGA_HDF_TRACE") && (++n <= 64 || n % 500 == 0 || getenv("OMEGA_HDF_TRACE")[0] == '2'))
            { extern unsigned long native_frame_counter; printf("  HDF read #%ld lba %u vbl %lu\n", n, lba, native_frame_counter); }
    }
    return pread(hdf_fd, buffer, 512, (off_t)lba * 512) == 512 ? 0 : -1;
}

int gayleDiskWrite(uint32_t lba, const uint8_t *buffer) {
    if (hdf_fd < 0 || lba >= hdf_sectors)
        return -1;
    return pwrite(hdf_fd, buffer, 512, (off_t)lba * 512) == 512 ? 0 : -1;
}

// OMEGA_HDF_ASYNC=<frames>: a 4 KB block not read before arrives that many
// frames after it is asked for, as on the board (slave/src/hdf.c), so the
// drive's busy wait can be tested here; else every sector at once.
static unsigned char hdf_have[1u << 16];   // per block: 0 no, 1 asked, 2 here
static unsigned long hdf_asked_at[1u << 16];
int gayleDiskReady(uint32_t lba, uint32_t n) {
    static long delay = -2;
    if (delay == -2) { const char *e = getenv("OMEGA_HDF_ASYNC"); delay = e ? atol(e) : -1; }
    if (delay < 0) return 1;
    extern unsigned long native_frame_counter;
    if (!n) n = 1;
    for (uint32_t b = lba / 8u; b <= (lba + n - 1u) / 8u && b < (1u << 16); b++) {
        if (hdf_have[b] == 2) continue;
        if (!hdf_have[b]) { hdf_have[b] = 1; hdf_asked_at[b] = native_frame_counter; }
        if (native_frame_counter < hdf_asked_at[b] + (unsigned long)delay) return 0;
        hdf_have[b] = 2;
    }
    return 1;
}
