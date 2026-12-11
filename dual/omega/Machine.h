// frank-amiga — the machine model, chosen at boot (before ChipsetInit()).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef OMEGA_MACHINE_H
#define OMEGA_MACHINE_H

// An A1200: the AGA chipset (Alice, Lisa) with a 68EC020. Otherwise an
// OCS A500 with a 68000.
extern int omegaAga;
// CPU cycles per DMA slot as a shift: 1 = 2 cycles (7.09 MHz, A500),
// 2 = 4 cycles (14.19 MHz, A1200).
extern int omegaCpuShift;
#define OMEGA_CPU_CYCLES_PER_SLOT (1 << omegaCpuShift)

// VPOSR bits 8-14: Agnus' ID (OCS 8361/8367: PAL 0x00, NTSC 0x10;
// Alice: PAL 0x23, NTSC 0x33).
#define OMEGA_AGNUS_ID(ntsc) \
    (omegaAga ? ((ntsc) ? 0x3300 : 0x2300) : ((ntsc) ? 0x1000 : 0x0000))

#endif
