# Changelog

## v2.1.2

- **The nr\_ logo** — types itself in before the menu. Any key or button
  skips it.

## v2.1.0

- **Gamepads** — a modern gamepad plays as a Kempston joystick through
  [Xpad](https://github.com/neilrackett/atarist-xpad), when a driver such
  as COMpad is in the AUTO folder and MD/Speccy is started from the
  desktop. It works the menu too.
- **Start it from the desktop** — hold Shift as the ST boots to skip
  MD/Speccy, then open `MDSPECCY.TOS` on the cartridge's drive (lower-case
  `c`) when you want it. The boot screen says which version it is.
- **Faster emulation** — the Z80 core runs in batches instead of a tick at
  a time and is dispatched through a jump table, for about half the work
  per frame in simulation.
- **Less for the ST to do** — only the Spectrum's picture is copied each
  frame, a fifth less than before, and the border is drawn only when its
  colour changes. A plain ST playing the beeper used to miss the odd frame.
- **Cleaner beeper on a plain ST** — the samples now alternate between two
  buffers, so a refill can't overwrite the ones still playing.
- **Fixed: exit hung a 512 KB ST** — two pieces of saved state overlapped,
  so the menu's exit had nothing right to go back to.
- **Builds stop at the first error** — a failed step used to be skipped,
  and the build could finish with an old binary in it.

## v2.0.0

- **ZX Spectrum 128K** — the 128 runs alongside the 48K: all eight RAM
  banks, `$7FFD` paging (RAM bank, screen bank, ROM, lock), both 128
  ROMs and the 128's timing. The menu's **boot** item starts either
  model from its ROM.
- **128K snapshots** — `.z80` (versions 1-3, including +2) and both
  sizes of 128K `.sna` load, and each snapshot starts on the model it was
  saved from. +2A/+3, Pentagon, SamRam and Timex snapshots, and `.sna`
  files saved with TR-DOS paged in, are rejected.
- **AY music on the YM2149** — the 128's AY registers are copied to the
  ST's own sound chip every frame, rescaled to its clock. On an STE the
  beeper plays alongside on DMA sound; on a plain ST the beeper is muted
  while music plays.
- **Faster screen** — the Spectrum screen is decoded straight into the
  ST's planar framebuffer, redrawing only rows that changed, which freed
  96 KB of RP2040 RAM for the 128's memory.
- **Runs in Hatari** — `make emu` builds MD/Speccy for your computer and
  runs it in Hatari with [EmuMD](https://github.com/neilrackett/emumd).

## v1.1.0

- **`.sna` snapshots** — 48K `.sna` files load from the SD app folder
  alongside `.z80` (27-byte register header + raw 48 KB RAM dump; the
  program counter is popped RETN-style off the snapshot stack). 128K
  `.sna` images are rejected — this is a 48K machine.
- **Cleaner beeper audio** — fixed three distortion sources: the per-VBL
  refill gate raced the ST VBL, so a lost race replayed a stale sample
  buffer for a frame and overran the beeper ring (the intermittent
  glitches); the decimator silently dropped ~0.4 ms of audio timeline
  every fill (division remainder), phase-jumping sustained tones at
  50 Hz; and duty-cycle volumes were mapped linearly onto the YM2149's
  logarithmic DAC, squashing the filtered edges into near-silence and
  adding harmonics. Windows now tile the fill span exactly and volumes
  go through an inverse-log table, so amplitude tracks duty.

## v1.0.0

First release of **MD/Speccy** — a ZX Spectrum 48K emulator for the
Atari ST / STE / MegaST(E), ported from
[zx2040](https://github.com/antirez/zx2040) (Andre Weissflog's `chips`
core + Salvatore Sanfilippo's RP2040 front-end, MIT) onto the
SidecarTridge framebuffer template.

- **Display** — the Spectrum's 256×192 bitmap+attribute VRAM is decoded
  directly into the chunked framebuffer, centred in the 320×200 screen
  (border fills the margin), with BRIGHT and FLASH honoured. The 16 ZX
  colours are published to the ST shifter palette.
- **Keyboard** — the whole Atari ST keyboard maps positionally onto the
  Spectrum: Shift → Caps Shift, Alt → Symbol Shift, Backspace/Delete →
  Delete, Caps Lock, and punctuation (the matrix supplies Symbol Shift).
- **Joystick / cursor** — the cursor cluster is a Kempston joystick, or
  the Spectrum cursor keys via a menu setting; a real ST joystick works
  as Kempston too, and Insert / Clr-Home are fire.
- **Menu** — ESC opens a game picker + settings (volume, border, cursor
  mode, …) with an about pop-over and an exit-to-GEM item; navigable by
  keyboard or joystick.
- **Audio** — the 1-bit Spectrum beeper is sampled and played out the
  YM2149 via the template's per-VBL fill callback (the RP2040 second
  core, previously used for PWM audio, is freed for the chunky→planar
  worker).
- **Games** — `.z80` snapshots load from the SD app folder (default
  `/speccy`); a small demo is seeded there when the folder is empty.

RAM notes: the Spectrum ROM is mapped from flash (not copied to RAM),
the ROM3 capture ring was shrunk 32 KB→4 KB (it only carries IKBD
bytes), and the ZX ROM dumps were made `const` so they live in flash.

## v1.0.0beta (2026-06-04)

First release of md-framebuffer-template.
