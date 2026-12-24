<a href="https://frank2350.com/"><img src="https://raw.githubusercontent.com/rh1tech/frank/master/.github/frank-banner.svg" alt="FRANK: small boards that run old computers and consoles. frank2350.com, rh1.tech, by Mikhail Matveev" width="100%"></a>

<p align="center"><a href="https://frank2350.com/"><b>frank2350.com</b></a> · <a href="https://frank2350.com/firmware">All firmware</a> · <a href="https://rh1.tech/">rh1.tech</a></p>

# frank-amiga

An Amiga emulator for RP2350 boards: the FRANK family and other boards with
8 MB PSRAM and a video output. A500, A500+, A600, A1200 and CD32 on a single
chip; or, on a two-chip FRANK Next, an A500 / A1200 with a chipset scheduled
DMA slot by DMA slot.

By **Mikhail Matveev** ([rh1tech](https://github.com/rh1tech), xtreme@rh1.tech).
The single-chip build is based on Drew's
[pico-amiga](https://github.com/drewpo28/pico-amiga): see
[Credits](#credits).

- Project: <https://github.com/rh1tech/frank-amiga>
- Releases (UF2 images for every board): <https://github.com/rh1tech/frank-amiga/releases>
- Platform: [frank-sdk](https://github.com/rh1tech/frank-sdk) (a submodule)

| | | |
|---|---|---|
| ![Welcome screen](docs/screenshots/welcome.png) | ![F12 settings](docs/screenshots/settings.png) | ![AROS on the A1200](docs/screenshots/aros.png) |
| The welcome screen | F12: settings | AROS (A1200) |
| ![Castlevania AGA, stage 1](docs/screenshots/castlevania-stage1.png) | ![Castlevania AGA, intro](docs/screenshots/castlevania-intro.png) | ![Sanity - Roots](docs/screenshots/roots.png) |
| Castlevania AGA (A1200, HDF) | Castlevania AGA, the intro | Sanity - Roots (AGA) |
| ![Sanity - Roots](docs/screenshots/roots-2.png) | ![Spaceballs - State of the Art](docs/screenshots/state-of-the-art.png) | ![Turrican II](docs/screenshots/turrican2.png) |
| Sanity - Roots | Spaceballs - State of the Art (A500) | Turrican II (IPF) |
| ![Lemmings](docs/screenshots/lemmings.png) | ![F11 file browser](docs/screenshots/files.png) | ![Workbench over composite](docs/screenshots/composite.png) |
| Lemmings (IPF) | F11: the file browser | Workbench 1.3 over composite PAL |

Screenshots are from a FRANK PGA (M2) through a capture card.

## Two builds

| | One chip (`src/`) | Two chips (`dual/`) |
|---|---|---|
| Boards | every frank-sdk board with a picture and 8 MB PSRAM: M2 (FRANK M2 / PGA / MegaFRANK / miniFRANK, Murmulator 2.0), M1 (Murmulator 1.x + Pico 2), PC (Olimex PICO-PC + Pico 2), Z0 (Waveshare RP2350-PiZero), FZ (FRANK Z0), FN (FRANK Nano), OL (Olimex RP2350pc), AF (Adafruit Fruit Jam), and the FRANK Next master halves NA / NB on their own | FRANK Next: rev A (NA master + SL slave), rev B (NB + SB) |
| Core | [pico-amiga](https://github.com/drewpo28/pico-amiga) by Drew: Musashi 68000 / 68EC020, chipset run in line slices | [Omega](https://github.com/h5n1xp/Omega) by Matt Parsons, via [rp2350-amiga](https://github.com/fboldog/rp2350-amiga) by fboldog: CPU and chipset on the slave, slot by slot; Denise on the master |
| Machines | A500, A500+, A600, A1200, CD32 | A500, A1200 |
| Disks | ADF, DMS, IPF, SCP, `.m3u` sets, HDF, WHDLoad `.lha` (A600 / A1200), CD32 `.iso` / `.cue` | ADF, IPF, SCP (with Copylock timing), HDF |
| Video | HDMI (HSTX or PIO) with sound, DVI, VGA, composite PAL / NTSC (M2); 720x576@50 (default), 640x480@60, 720x480@60, 800x600@60; a CRT look (scanlines, aperture grille) on HSTX, scanlines on PIO HDMI and VGA | HDMI 640x480@50/60 |
| Status | runs on the FRANK PGA (M2); see [Status](#status) | ported to the FRANK Next, not yet run there (developed on the FRANK Core 2 Proto) |

What the second chip buys is in [Why two chips](#why-two-chips-accuracy).

## Downloads

Each release has, for every board, an HDMI image (HDMI with sound) and a DVI
image (no HDMI data islands, for older DVI monitors; sound on the board's own
audio output), and for the M2 a composite image (PAL or NTSC on its DAC
ladder):

```
frank-amiga_<board>_hdmi_504_<version>.uf2
frank-amiga_<board>_dvi_504_<version>.uf2
frank-amiga_m2_composite_504_<version>.uf2
frank-amiga-next_<na|nb>_master_504_<version>.uf2    two chips: the master half
frank-amiga-next_<sl|sb>_slave_504_<version>.uf2     two chips: the slave half
```

`<board>` is the frank-sdk board name in lower case (`m2`, `m1`, `pc`, `z0`,
`fz`, `fn`, `ol`, `af`, `na`, `nb`). Hold BOOTSEL while plugging the board in
and copy the UF2 onto the drive that appears (or `picotool load -x`). All
images run at 504 MHz; the release images take USB keyboards, mice and pads on
the board's USB host port (on the Z0, either of its two USB-C sockets).

## Getting started

Put a FAT32 or exFAT microSD card in the board:

```
/amiga/frank-amiga.ini     settings (F12 writes it): machine, kick, df0..., hdf, video, audio
/amiga/kick/               Kickstart images (your own licensed copies) or AROS
                           (aros-rom.bin + aros-ext.bin, or a ROM with ext.rom beside it)
/amiga/adf/                floppy images: .adf .dms .ipf .scp, .m3u disk sets
/amiga/hdf/                hard disk images (A600 / A1200)
/amiga/cd/                 CD32 images (.iso, .cue)
/amiga/snapshots/          snapshots (one chip)
/amiga/whdload/            WHDLoad files and the built volumes (one chip)
```

Commodore's Kickstart ROMs are not included: use your own copies, under any
name. With no ini the firmware picks one from `/amiga/kick/` by itself (1.3 for
the A500, 3.x for the A1200). AROS, the free replacement ROM, is built into
the one-chip images (`roms/aros/`, AROS Public License) and boots A500 and
A1200 software: when there is no card, or no Kickstart on it, the firmware
says so and offers to start AROS, and otherwise waits for a card or a ROM.
Changing the model in F12 > Machine takes the card's Kickstart for it (1.3 for
the A500, 2.0x for the A500+ and A600, 3.x for the A1200 and CD32) when the
chosen one does not suit it. Pick a disk in F11 and the machine starts. The two builds share the folder and the ini's common keys (`machine`,
`kick`, `df0`, `hdf`).

## Keys

- **F12** settings: Machine (model, Kickstart, memory, chip bus, reset, cold
  start), Drives (DF0-DF3, drive count, floppy speed 1x-8x, warp while
  loading, hard disk, CD; the pickers browse the card's folders, a big one
  a page at a time), Snapshots, Audio (volume, output, the A500's or
  A1200's filter, stereo separation, drive sound), Input (arrow keys as
  joystick, keypad as mouse, pad ports, mouse speed, invert mouse Y), Display
  (video mode or TV system, position, centring, frame skipping, drive icon,
  performance meter, CRT effect and scanline strength on HSTX, scanlines on
  PIO HDMI and VGA, VGA colours), Save settings.
  Enter or a pad's A opens and changes, Esc or B goes back, the arrows move.
- **F11** file browser: a disk goes into a drive or boots; a Kickstart, hard
  disk, WHDLoad archive, CD image or snapshot does what it is for; a letter
  jumps to the first name with it.
- **DEL held at power-on**: plain DVI, the sound on the board's own output and
  the default video mode, saved (for a display that shows nothing).
- **Win+F2** warp (as fast as the board goes, silent), **Win+J** arrow keys
  as joystick, **Win+M** keypad as mouse (8 2 4 6 and the diagonals move it,
  0 / 5 left button, . / Enter right): each says what it did at the top of
  the screen.
- Win+H = Help, Windows keys = Amiga keys, Menu = right Amiga.
- Joystick (port 2): USB/XInput/NES pad 1 (port 1: pad 2), or the arrow keys
  with Right Ctrl as fire (Input > Arrow keys as joystick).

## Status

On a FRANK PGA (M2) at 504 MHz, one chip:

- All 16 scene.org test demos run at 50 frames a second (A500, Kickstart 1.3):
  State of the Art, Enigma, Hardwired, 9 Fingers, Arte, Interference, Desert
  Dream, Kefrens Megademo VIII and Psychoball, Mental Hangover, Mind Riot,
  Turmoil, Hospital Since Friday.
- Games from IPF/SCP originals: Turrican II, Lemmings, Speedball 2, Lotus II,
  Cannon Fodder, Monkey Island, Another World; from ADF: Dune II, HeroQuest.
- AGA (A1200, AROS): Castlevania AGA (from its hard disk image) plays at 47-50
  frames a second drawn in stage 1. Sanity's Roots runs, most of its parts at
  50 (its heaviest at 24-44). Both were checked frame by frame against PUAE
  (the WinUAE core) as a reference.
- Video: HDMI and DVI over HSTX and over the PIO scan-out, at 720x576@50,
  640x480@60 and 720x480@60, VGA, and composite PAL / NTSC (M2). PIO HDMI runs
  on the PGA's pins and on a Waveshare RP2350-PiZero (Z0), with a keyboard on
  either of its USB sockets.
- Copylock: a flux image's timed track (its bit cells vary) turns at its real
  speed, with its index at the track's start, sync words that come round as
  the disk turns and a working DSKBYTR - Sensible World of Soccer 96/97
  passes Rob Northen's Copylock.
- Pinball Fantasies' IPF is the AGA version: its boot block wants Kickstart
  2.0 or later (it boots on the A600 / A1200 with AROS, up to its manual
  question); on Kickstart 1.3 it stays at the insert-disk screen, as on an
  A500.
- In the 480-line modes and on composite the picture follows what the Amiga
  shows: 240 lines or fewer centred, a full 256-line PAL screen from its top
  (the bottom 16 lines go; 720x576 shows them all).
- Two chips: ported to the FRANK Next on frank-sdk; it builds, but has not been
  run on a Next yet.

## The single-chip build: pico-amiga and what changed

The idea of a full Amiga on one RP2350, and the emulator core of the
single-chip build, come from Drew's
[pico-amiga](https://github.com/drewpo28/pico-amiga). frank-amiga took it at
commit [`6864abe`](https://github.com/drewpo28/pico-amiga/commit/6864abe),
took the emulation fixes of
[v0.1.2](https://github.com/drewpo28/pico-amiga/releases/tag/v0.1.2), and
kept, from it:

- the emulation (`src/amiga/`): Agnus, Denise, Paula, the CIAs, copper,
  blitter, floppy, Gayle IDE, Akiko (CD32), the battery clock, snapshots, and
  the A500 / A500+ / A600 / A1200 / CD32 machines;
- Musashi as the 68000 and 68EC020, with its hot handlers run from SRAM;
- the video back-ends: HSTX, PIO TMDS and VGA, the 50 Hz modes, HDMI sound;
- the disk and file code: DMS, LHA, the FFS volume builder, WHDLoad boot, CD
  images, Kickstart handling;
- the design: chip RAM in PSRAM through the XIP cache, Denise's rendering on
  core 1, frame skipping when a frame runs late.

What frank-amiga changed:

**Platform.** pico-amiga is built on pico-speccy's drivers. frank-amiga builds on
[frank-sdk](https://github.com/rh1tech/frank-sdk): its board files (pins, HDMI
lane order, PIO instances), clocks and PSRAM / flash timing, microSD and
FatFs, USB host, PS/2 and NES input, I2S / PWM sound, the USB CDC console,
crash recovery and safe mode, and flashing through the console. The board list
is frank-sdk's (above) instead of pico-amiga's `-DBOARD=` set. Everything runs
at a fixed 504 MHz, where pico-amiga starts at 252 MHz and offers 378 / 504 /
540 MHz in a menu.

**Menus and look.** pico-amiga's menu (pico-speccy's) is replaced by
frank-nes's menus (`src/fw/menu/`): 640x480 in 256 colours with the Inter
fonts, in Workbench 1.3's blue and orange with a Topaz logo. The welcome
screen drops the letters in and bounces the Boing ball; F12 settings, the F11
file browser and the requesters (no Kickstart: start AROS) follow frank-nes.
They need no memory of their own in SRAM: the screen is drawn in PSRAM and
each line goes into the framebuffer's interlace rows, 16 colours a line, which
every scan-out already shows at full resolution. The two-chip build keeps the
Workbench-style menus of frank-dino (`src/ui/`). Settings live in
`/amiga/frank-amiga.ini`.

**Disks.** IPF and SCP flux images, with the two-chip build's decoders
(`src/flux/`). The floppy DMA finds sync words at any bit position, which
flux tracks need.

**Video.**
- A DVI build (no HDMI data islands), and plain DVI at run time on the HDMI
  build: whenever the sound goes to the board's own output, and after DEL at
  power-on.
- Composite PAL / NTSC on the M2's DAC ladder (`-DAMIGA_COMPOSITE=ON`):
  frank-sdk's tv-software encoder fed from the framebuffer's rows, hires
  pixel pairs averaged, the menus in its 640x480 interlaced mode.
- The CRT look (frank-nes's) on HSTX: scanlines and an aperture grille, done
  on the expanded pixel words with shifts and masks. On PIO HDMI and VGA,
  pico-amiga's Light / Dark scanlines and its VGA colour modes.
- Back from DVI to HDMI at run time the HDMI link drops for a quarter of a
  second, so that a sink that locked on the DVI picture takes HDMI (and its
  sound) anew (frank-sdk's hdmi_pio fix).
- HSTX: an interlaced row's two lines no longer share a line buffer (the
  second overwrote the first while it was being sent).
- The PIO scan-out's pixel characters are now the ones a TMDS encoder sends
  (`src/fw/tmds_pair.h`). With pico-speccy's balanced pairs, an MS2130 HDMI
  capture card showed no signal: some had 6-8 bit transitions, which a
  receiver takes for control characters, and others used the XOR/XNOR coding
  an encoder would not pick.
- HSTX lanes and pins come from the board files.
- The VGA probe is optional.

**Emulation fixes**, each found on a game or demo:
- Paula's interrupts reach the CPU a few cycles after INTREQ is set, as on
  hardware. AROS's own VERTB handler had always cleared the bit before
  Castlevania's poll could see it.
- INT2 and INT6 are level inputs: a flag that Gayle or a CIA still holds does
  not clear. Castlevania's level-2 handler clears PORTS before chaining to
  AROS, so the hard disk interrupt was lost.
- A display window whose stop line (from DIWHIGH) is above its start line
  wraps, like Agnus's flip-flop. Castlevania stayed black.
- AGA SSCAN2 (FMODE bit 15): the sprite comparator leaves out x bit 8, so a
  sprite starts at x and again 256 pixels on. Castlevania's sky and back wall
  are four 64-pixel sprites ringed this way; only half of each was shown.
- Sprites only show on lines with bitplane DMA (Denise opens a line at its
  first BPL1DAT). Castlevania's intro text ran down the screen in streaks.
- Framebuffer rows past the frame's last beam line are blanked. A blue line
  stayed at the bottom of every picture.

**Speed.**
- The busy-wait skipper also recognises a compiler's wait on a flag behind a
  pointer.
- On a 6-plane AGA screen with KILLEHB, a colour write now changes one entry
  of the colour table instead of rebuilding it.
- A frame is skipped only once the emulation is a quarter of a frame behind
  (it was 1 ms).

Castlevania's stage 1 went from 20-26 to 47-50 frames a second drawn. The
heaviest parts of Roots went from 25-30 to mostly 50.

**Bench.** A console with commands for keys, mouse, joystick, disks, memory
and registers, profiling and file transfer; `flash.sh`, test tools, and
`release.sh` for the release matrix.

## Why two chips: accuracy

The two-chip build is the accurate one. It runs on the FRANK Next: two
RP2350s joined by an 8-bit PIO bus in each direction (about 32 MB/s measured
on the FRANK Core 2 Proto).

- **The slave** is the Amiga's motherboard. It runs the 68000 / 68EC020 and
  Omega's chipset: Agnus's DMA is scheduled slot by slot in every line
  (bitplanes, sprites, copper, audio, disk, refresh). The blitter only gets
  the slots nothing else takes, so it competes with the copper, the bitplanes
  and the CPU as on the real machine. The CPU is interleaved with the chipset
  and never runs more than 128 slots ahead of it on the A500 (384 on the
  A1200). The CIA timers, Paula's timing and the disk DMA run there too.
- **The master** is Denise and everything around the machine. It renders the
  picture from the slave's stream of fetched bitplane and sprite words and
  register writes, and does the HDMI, the sound output, the microSD card, the
  USB input and the menus. It also decodes IPF / SCP images and serves floppy
  tracks and hard disk sectors over the link.

What that gives over the single-chip build:

| | One chip (pico-amiga core) | Two chips (Omega) |
|---|---|---|
| CPU vs chipset | in slices of 32 colour clocks; within a slice the copper and the CPU are not ordered against each other | slot by slot, the CPU at most 128 slots ahead (A500) |
| Blitter | a blit is done the moment it starts; only its busy time is modelled | runs in free DMA slots and takes them from the CPU |
| Disk timing | flux images play at a uniform bit rate | each flux cell's timing is kept: protections that time the disk (Rob Northen Copylock, Cannon Fodder from an SCP) pass |
| Copper/CPU raster tricks | right to within a slice | right to the slot |

The single chip is enough for the great majority of games and demos (the
lists above), runs on every board, and has the A600, CD32, WHDLoad and more
video modes. The two chips are for what depends on exact timing, at the cost
of a second RP2350, A500 / A1200 only, and 640x480 output.

## Build and flash

```sh
git submodule update --init
./build.sh M2                    # the bench build: USB CDC console, PS/2 + NES input
./build.sh M2 hid                # the release build: the USB port is the keyboard/mouse/pad host
./build.sh M2 -DROMS_DIR=~/roms  # Kickstarts built in (src/fw/roms.cmake lists the file names)
./flash.sh PGA                   # ~BOOT~ + picotool by serial (frank-sdk/docs/bench.md)

./build.sh M2 hid -DAMIGA_OUTPUT=dvi        # DVI: no data islands, sound on the board's DAC
./build.sh M2 -DFRANK_HDMI_BACKEND=pio      # the PIO scan-out on an HSTX board
./build.sh M2 hid -DAMIGA_COMPOSITE=ON      # composite PAL / NTSC
./build.sh C2                    # two chips, FRANK Next rev A: NA master + SL slave
./build.sh C2B                   # rev B: NB + SB
./release.sh 2.00                # the release matrix: every board x {hdmi, dvi}, M2 composite, the Next pairs
```

Everything runs at 504 MHz, the PSRAM at 126 MHz (504 / 4, within the
APS6404L's rating; `-DAMIGA_PSRAM_MHZ=` for another limit) and the flash at
the board file's speed; cmake refuses another `FRANK_CPU_MHZ`. Images land in
`build/<board>[-hid][-options]/<board>_frank-amiga_<hdmi|dvi>[-pio].uf2` and
`build/<board>-dual/<board>_frank-amiga-{master,slave}.uf2`; `release.sh`
copies them to `release/`.

## Bench console (one chip)

`~C help~` on the USB CDC console lists the commands: `key`, `type`, `mouse`,
`joy`, `df0`-`df3`, `boot`, `kick`, `machine`, `reset`, `stat`, `perf on`
(where the frame time goes), `meter on|off`, `menu`, `ls`, `cat`, `mv`,
`upload`, `state save|load`, `flux` (an IPF/SCP track decoded), `peek`,
`find`, `regs`, `prof` / `prof1` (PC samples of core 0 / core 1). Tools:

- `tools/m2_suite.py`: boot a list of demos, fps and frames over a minute each;
- `tools/game_check.py`: boot games, get past the title, measure, grab a frame;
- `tools/bench.py`: load a snapshot, average the PERF line, profile a core.

The two-chip build's bench tools (FRANK Core 2 Proto) are in `dual/tools/`.

## Credits

- **Drew** ([drewpo28](https://github.com/drewpo28)) and
  [pico-amiga](https://github.com/drewpo28/pico-amiga): the single-chip
  Amiga on an RP2350, the idea and the code the single-chip build stands on
  (see [above](#the-single-chip-build-pico-amiga-and-what-changed)). The
  credits of pico-amiga's own README apply to the parts it brought along.
- **Matt Parsons** ([h5n1xp](https://github.com/h5n1xp)): the
  [Omega](https://github.com/h5n1xp/Omega) Amiga emulator, the two-chip
  build's chipset.
- **fboldog**: [rp2350-amiga](https://github.com/fboldog/rp2350-amiga), Omega
  on the RP2350.
- **Karl Stenerud**: [Musashi](https://github.com/kstenerud/Musashi), the
  68000 / 68EC020 in both builds.
- **pico-speccy** (Drew): the PIO TMDS pin format and the 50 Hz mode table.
  **frank-dino**: the two-chip build's menu UI, after pico-speccy's.
  **frank-nes**: the one-chip build's menus and its CRT look; the
  [Inter](https://rsms.me/inter/) fonts (Rasmus Andersson, SIL Open Font
  License 1.1).
- frank-sdk's composite encoder: tv-software from murmnes, via frank-msx.
- xDMS 1.3 (Andre Rodrigues de la Rocha, Heikki Orsila): the DMS unpacker.
  The LHA unpacker follows LHa (Haruyasu Yoshizaki) and ar002 (Haruhiko
  Okumura). Kickstart relocation tables: SKick 3.46 (Pavel Troller).
- frank-sdk and its third-party parts: FatFs (ChaN), TinyUSB (Ha Thach), and
  the others listed there.
- [PicoDVI](https://github.com/Wren6991/PicoDVI) (Luke Wren): the TMDS
  character pairs the PIO scan-out now uses.
- References used for comparison, no code taken: WinUAE / PUAE (the
  libretro-uae core) and vAmiga.
- [AROS](https://aros.sourceforge.io/): the free Kickstart replacement, built
  into the one-chip images (the AROS Development Team; the m68k ROMs as built
  by [warpdesign](https://github.com/warpdesign/AROS), release
  rom-a5f7f1739b).

WHDLoad is copyright Bert Jahn and is not included; frank-amiga is
non-commercial. Kickstart ROMs, WHDLoad and Amiga software are not part of
this project: use your own licensed copies (or AROS).

## License

GPL-3.0-or-later (`LICENSE`). Parts keep their own terms:

| Part | Origin | License |
|---|---|---|
| `src/amiga/`, `src/musashi/` (generated tables), `src/fw/` (most), the DMS / LHA / FFS / WHDLoad code | pico-amiga (Drew) | GPL-3.0 |
| `src/musashi/` | Musashi, Karl Stenerud | MIT-style |
| `src/fw/dms.c` | xDMS 1.3 | public domain |
| `src/ui/` | frank-dino (after pico-speccy's UI) | GPL-3.0 |
| `src/fw/menu/` | frank-nes's menus; `fonts/`: Inter | GPL-3.0; the fonts SIL OFL 1.1 (`src/fw/menu/fonts/OFL.txt`) |
| `roms/aros/` | AROS (the AROS Development Team) | AROS Public License 1.1 (`roms/aros/LICENSE`) |
| `dual/omega/`, `dual/native/`, files marked MPL-2.0 | Omega by Matt Parsons, via fboldog/rp2350-amiga | MPL-2.0 |
| `frank-sdk/` | frank-sdk | MIT (its third-party parts their own) |

Copyright (c) 2026 Mikhail Matveev.
