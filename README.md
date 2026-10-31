# frank-amiga

Amiga 500 and Amiga 1200 emulator for the FRANK Core 2 Proto board (two
RP2350s).

- **Slave** (RP2350A): 68000, Agnus (DMA slots, copper, blitter), CIAs, Paula timing.
- **Master** (RP2350B): Denise rendering, HDMI (HSTX), I2S audio, microSD, USB keyboard/mouse.

Built on [Omega](https://github.com/h5n1xp/Omega) by way of
[fboldog/rp2350-amiga](https://github.com/fboldog/rp2350-amiga) (MPL-2.0).

## Build and flash

```sh
./build.sh                       # both halves (same clk_sys: 504 MHz)
tools/flash.sh slave  build/slave/frank-amiga-slave.elf
tools/flash.sh master build/master/frank-amiga-master.elf
python3 tools/uart.py master send "help\r" --until "^OK"
```

Bench instruments (probes, chip IDs, capture devices) are in `tools/bench.conf`.

Testing: `tools/native_regress.sh out.txt` hashes native frames (compare two
runs to prove a change neutral); `tools/hw_suite.sh` boots each demo of the SD
card's test set on the board and reports fps, last PC and hang/reset flags
(`tools/hw_triage.sh disk.adf` for one).

## microSD layout

```
/amiga/frank-amiga.ini      kick=/amiga/kick/kick13.rom
                            ext=/amiga/kick/aros-ext.bin   (optional, AROS)
                            df0=/amiga/adf/game.adf        (optional)
                            df1=/amiga/adf/game-2.adf      (optional; connects DF1)
                            drives=2                       (DF1 connected, empty)
                            joykeys=arrows                 (off | arrows | numpad)
                            video=pal                      pal | ntsc (60 Hz, 263 lines)
                            chip=512                       chip RAM KB: 512 | 1024 | 2048
                            slow=512                       slow RAM KB at $C00000: 0 | 512 | 1024
                            machine=a1200                  a500 (default) | a1200
/amiga/kick/                Kickstart images (your own licensed copies, or AROS)
/amiga/adf/                 disk images: .adf, .scp flux images and .ipf (SPS/CAPS)
                            images (copy protections such as Rob Northen Copylock
                            work from the last two)
```

At power-on the master uploads the configured ROMs and disks to the slave and
starts the machine. Disks are writable: tracks a program writes are saved back
into the ADF file on the card about a second later.

## Controls

- USB keyboard and mouse on the master's USB port (a hub for both). The
  menus are frank-dino's (ported in `master/src/ui/`): modal and full
  screen, the Amiga frozen while they are open. F12 opens the settings:
  Machine (A500/A1200, Kickstart, A500 memory, PAL/NTSC, reset, cold
  start), Drives (DF0, DF1, hard disk from `/amiga/adf` and `/amiga/hdf`,
  floppy speed), Savestates (`/amiga/states/<hard disk or DF0's disk>.sav`),
  Audio, Input (keyboard joystick), Display (performance meter), and saving
  the settings to frank-amiga.ini. Changes apply at once; those that need
  it restart the Amiga. F11 opens the file browser: a disk image goes into
  DF0 or DF1 or boots, a Kickstart or hard-disk image restarts the Amiga
  with it, a savestate loads; F3 filters by name. An A1200 with a pre-3.0
  Kickstart gets AROS; a floppy in DF0 boots before the hard disk. The
  Amiga's Help key is on Insert.
- Joysticks: USB gamepad 1 is the joystick in port 2 (games), gamepad 2 the
  one in port 1; d-pad or left stick, A fire, B second button. Without a pad,
  `joykeys` makes the arrows (Right Ctrl/Alt fire) or the numpad (0/. fire)
  port 2's joystick.
- Console (UART0, 115200): `df0`/`df1 <path|none>` change disks, `kick`/`ext
  <path>` change ROMs and cold-start, `boot` rereads the ini, `reset` is
  Ctrl-Amiga-Amiga, `type`/`key`/`mouse`/`joy` drive input, `fm`/`osd`/`osdkey`,
  `vol`, `mem <chip KB> <slow KB>` (RAM, cold-start), `floppy turbo|real`,
  `stats`.
- Floppy speed: turbo by default (disk DMA reads as fast as it asks). With
  `floppy=real` (ini, console `floppy real` or the F12 menu; applied at once)
  disks turn at their real speed, 2 us a bit, ~0.4 s a track: loading takes
  as long as on an A500, and demos that show something while they load keep
  their timing.

## Status

- Both halves at 504 MHz; HDMI 640x480@50 locked to the emulated PAL frame
  (640x480@60 for an NTSC machine: `video=ntsc`, console `standard ntsc` or
  the F12 menu; a change restarts the board),
  Paula on the I2S DAC, microSD, USB HID.
- Machine: an A500 by default (512 KB chip + 512 KB slow RAM, smaller chip
  sizes mirroring as Agnus does), up to 2 MB chip / 1 MB slow.
- A1200 (`machine=a1200`, console `machine a1200`): AGA chipset, 68EC020 at
  14 MHz, 2 MB chip RAM and 2 MB Fast RAM (autoconfig, as a trapdoor card).
  AGA: 256 colours of 24 bits (BPLCON3 BANK/LOCT), 8 bitplanes, FMODE 32/64-bit
  bitplane and sprite fetch, HAM8, BPLAM, BRDRBLNK, wide sprites with
  ESPRM/OSPRM colour banks; SUPERHIRES shows every other pixel. Not yet: AGA
  dual playfield (PF2OF), sprites over HAM rows, SPRES and the 35 ns sprite
  positions, DIWHIGH/BEAMCON0 display modes. It needs an A1200 Kickstart
  (3.0/3.1, 512 KB) or AROS (`kick=aros-rom.bin`, `ext=aros-ext.bin`); AROS
  lists its ROM as memory, which some trackloaders take for Fast RAM, so the
  A1200 always has Fast RAM.
- Chipset: OCS with dual playfield, interlace (woven), collisions, audio
  attach, overscan-aware vertical window, two floppy drives with writes.
- Blits are computed at once but end (BBUSY, interrupt) after their real
  duration.

See `docs/bringup.md`.

## License

frank-amiga is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version (`LICENSE`). Files marked `SPDX-License-Identifier: GPL-3.0-or-later`
are this project's own.

It includes code under other, GPL-compatible licenses; those files keep their
own terms and notices:

| Part | Origin | License |
|---|---|---|
| `third_party/omega/` (except Musashi), `native/`, files marked MPL-2.0 or derived from rp2350-amiga (`slave/src/platform/`, `master/src/denise/`, `common/amiga/`) | Omega by Matt Parsons, via [fboldog/rp2350-amiga](https://github.com/fboldog/rp2350-amiga) | MPL-2.0 |
| `third_party/omega/m68k*` | Musashi 3.4, Karl Stenerud | MIT-style (see file headers) |
| `master/lib/fatfs/` | FatFs, ChaN | BSD-style (see `ff.c`) |
| `master/lib/sdcard/` | Elehobica | BSD-2-Clause (`master/lib/sdcard/LICENSE`) |
| `master/src/usb/` (HID, XInput) | usb64, Ryan Wendland and others | MIT |
| `master/src/osd_font.h` | xrip/pico-nes | GPL-3.0 |

Kickstart ROMs and Amiga software are not part of this project; use your own
licensed copies (or AROS).
