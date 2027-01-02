# MD/Speccy

<img alt="Jetpac running on MD/Speccy" src="desc/jetpac.webp" width="640" />

Microfirmware for the [SidecarTridge Multi-device](https://sidecartridge.com) by [Neil Rackett](https://neilrackett.com/atarist)

## Introduction

MD/Speccy turns your SidecarT into a ZX Spectrum 128K running on your Atari ST!

Don't have any games yet? Don't worry, MD/Speccy comes with 2 built-in demos, including my own ZX Spectrum port of [Pong Wars](https://github.com/neilrackett/zxspectrum-pongwars/releases), and there are loads of classic games available on [Internet Archive](https://archive.org/details/zx_spectrum_tosec_set_september_2023) and [World of Spectrum](https://worldofspectrum.org/).

Any 48K or 128K game in `.z80` or `.sna` format can be played using the Atari ST keyboard or a joystick, just drop them into the `/speccy` folder of your SD card and they'll appear on the menu. Each snapshot starts on the Spectrum it was saved from, and the 128K's AY music plays on your ST's own sound chip (a close relative of the AY). On an STE the beeper plays alongside it; on a plain ST the sound chip can only do one at a time, so beeper sounds are muted while music is playing. Snapshots from the +2A/+3, Pentagon, SamRam or Timex machines, or saved with TR-DOS paged in, won't load.

Ported from Andre Weissflog's [`chips`](https://github.com/floooh/chips), via Salvatore Sanfilippo's [zx2040](https://github.com/antirez/zx2040), so a massive thank you to both of them for their fantastic work!

## Controls

The whole Atari ST keyboard maps onto the Spectrum, positionally: letters,
digits and punctuation are 1:1, **Shift** is Caps Shift, **Alternate** is
Symbol Shift, **Backspace** / **Delete** are Delete, and **Caps Lock** is
Caps Lock.

| Context | Key                                | Action                                                                      |
| ------- | ---------------------------------- | --------------------------------------------------------------------------- |
| Play    | Letters / digits                   | Spectrum keys, 1:1                                                          |
|         | `. , ; ' / - =`                    | Same symbol (Symbol Shift applied for you)                                  |
|         | Shift / Alternate                  | Caps Shift / Symbol Shift                                                   |
|         | Caps Lock                          | Caps Lock                                                                   |
|         | Backspace / Delete                 | Delete                                                                      |
|         | ↑ ↓ ← →                            | Kempston joystick — or the Spectrum cursor keys, via the **cursor** setting |
|         | Insert / Clr Home                  | Fire (only when **cursor** is set to the Kempston joystick)                 |
|         | Esc                                | Open the menu                                                               |
| Menu    | ↑ ↓                                | Choose a game or setting                                                    |
|         | ← →                                | Change the selected setting                                                 |
|         | Return / Space / Insert / Clr Home | Select                                                                      |
|         | Esc                                | Close the menu                                                              |

A real ST joystick works as Kempston too, and so does a [gamepad](#gamepads).

The menu also has a **boot** item (← → to choose 48K or 128K, then select to start that Spectrum from its ROM), an **about** item (version and credits) and an **exit** item to quit back to GEM. On a TT, a **TT speaker** setting turns the TT's internal speaker on (1) or off (0, the default); it goes back to how TOS had it when you exit. In the 128K's start-up menu, use Shift+6 / Shift+7 (or set **cursor** to keys) and Return.

### Gamepads

MD/Speccy works with any gamepad that has an [Xpad](https://github.com/neilrackett/atarist-xpad) driver, such as COMpad. The driver goes in your ST's AUTO folder, which runs after the cartridge, so MD/Speccy has to be [started from the desktop](#starting-it-from-the-desktop) to find it.

| Context | Gamepad               | Action                                     |
| ------- | --------------------- | ------------------------------------------ |
| Play    | D-pad / left stick    | Kempston joystick                          |
|         | Any face button       | Fire                                       |
|         | Start                 | Enter                                      |
|         | Select / Guide        | Open the menu                              |
| Menu    | D-pad / left stick    | Choose a game or setting, change a setting |
|         | South / Start         | Select                                     |
|         | East / Select / Guide | Close the menu                             |

South is the button nearest you (A on an Xbox pad, cross on a PlayStation one) and East is the one on the right (B or circle).

### Starting it from the desktop

MD/Speccy starts by itself when your ST boots, and any key or button skips the nr\_ logo. To go to the desktop instead, hold either **Shift** key as it boots. You can then start MD/Speccy at any time by opening the cartridge's drive (the lower-case `c`) and running **MDSPECCY.TOS**; the menu's **exit** item brings you back to the desktop. If there's no icon for that drive, add one with **Install Disk Drive** in the desktop's Options menu, giving its letter as a lower-case `c`.

It uses the memory from 444 KB to 512 KB, so if an accessory or a resident program is already there it says so and leaves your ST as it was.

## Installation

1. Download the latest `.uf2` and `.json` from the [releases page](https://github.com/neilrackett/md-speccy/releases).
2. Copy both files to the `/apps` folder of your SidecarT's microSD card.
3. Optionally, copy your `.z80` or `.sna` Spectrum games into a `/speccy` folder on the same microSD card.
4. On the Booster screen, press ESC for the app list and select MD/Speccy.
5. To return to Booster, power on your ST while holding the SELECT button on your SidecarT.

## Hardware requirements

- [SidecarTridge Multi-device](https://sidecartridge.com) (RP2040-based ROM cartridge emulator)
- Atari ST, STE, MegaST, or MegaSTE (low or medium resolution — high-res falls back to GEM)
- A microSD card for your games
- Raspberry Pi Debug Probe or Picoprobe for flashing/debugging (optional, for development)

## How it works

The RP2040 runs the full Spectrum on Core 0 and decodes its video memory straight into the framebuffer; the m68k blits that to the ST screen every VBL. Input and audio ride the cartridge bus in both directions.

```
IKBD keyboard bytes        ──$FB82xx──►  demux → Spectrum keys / Kempston
Xpad gamepad per VBL       ──$FB88xx──►  Kempston / menu
Blit to ST screen per VBL  ◄──$FAA000──  Spectrum VRAM → ST planar (changed rows)
Border, when it changes    ◄──$FA4522──  Spectrum border colour
YM registers per VBL       ◄──$FA4500──  128K AY registers (music)
Timer-B: write YM volumes  ◄──$FA4100──  beeper → (vA,vB) pairs, filled per VBL
```

MD/Speccy runs almost entirely on the SidecarT, with the ST providing the screen, keyboard and sound.

## Building

```bash
# Once, after cloning
git submodule update --init lib/xpad

# Production build (pico_w) — uses uuid.txt / APP_UUID_KEY
make build

# Debug build (bumps the patch version)
make debug

# Open a UART console on the debug probe
make uart
```

### Running it on your computer

MD/Speccy also runs in [Hatari](https://www.hatari-emu.org) with [EmuMD](https://github.com/neilrackett/emumd), which builds the firmware for your computer and plays the part of the SidecarT, so you can try changes without flashing anything:

```bash
git submodule update --init emu/emumd
make -C emu/emumd hatari   # once: builds EmuMD's Hatari and fetches EmuTOS
make emu                   # MACHINE=st for a plain ST, RECORD=out.avi to record
```

The emulated microSD card is the `emu/sd` folder, so put your games in `emu/sd/speccy`. The emulated SidecarT is infinitely fast, so speed still needs checking on real hardware.

For more on coding for the SidecarT, [the docs are here](https://docs.sidecartridge.com/sidecartridge-multidevice/programming/).

## License

Source code is licensed under the GNU General Public License v3.0. See [LICENSE](LICENSE) for the full text. The vendored emulator core (`rp/src/zx/`) retains its original MIT / zlib licences.

Controller input via Xpad, Copyright (c) 2026 Neil Rackett, BSD-2-Clause.

Hero image remixed under [CC BY-SA 4.0](https://commons.wikimedia.org/wiki/File:Atari_1040_ST_FM_with_a_monochrome_monitor.jpg) license.
