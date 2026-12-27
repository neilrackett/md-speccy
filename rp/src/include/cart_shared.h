/**
 * File: cart_shared.h
 * Description: Cart 64 KB shared-region layout + cart-bus helpers.
 *
 * The cart shared region at $FA0000..$FAFFFF on the m68k mirrors RP
 * RAM starting at __rom_in_ram_start__. This header defines the
 * region's sub-block offsets (cart image, command sentinel, dirty
 * frame counter, indexed shared variables, APP_FREE, framebuffer)
 * plus the cart_asM68kLong() helper for exact-value uint32_t RP→
 * m68k writes (see project_cartbus_long_byteswap memory note).
 *
 * The constants used to live in `chandler.h` under the `CHANDLER_*`
 * prefix. The chandler / TPROTOCOL command-channel machinery was
 * removed; the layout constants survived the
 * cull because IKBD and the framebuffer pipeline both need them.
 *
 * Layout must match target/atarist/src/main.s on the m68k side.
 */

#ifndef CART_SHARED_H
#define CART_SHARED_H

#include <inttypes.h>
#include <stdbool.h>

/* All offsets are relative to __rom_in_ram_start__, which mirrors
 * ROM4_ADDR ($FA0000) on the m68k side. Layout (single source of
 * truth, must match target/atarist/src/main.s):
 *
 *   $FA0000  CARTRIDGE             m68k header + code (max 16 KB).
 *   $FA4000  CMD_MAGIC_SENTINEL    4 B  (m68k polls here for
 *                                        NOP / RESET / BOOT_GEM / START)
 *   $FA4004  (reserved)            8 B  (was RANDOM_TOKEN +
 *                                        RANDOM_TOKEN_SEED for the
 *                                        former TPROTOCOL handshake;
 *                                        unused)
 *   $FA400C  FB_FRAME_COUNTER      4 B  (unused: the m68k blits
 *                                        every VBL; kept so the
 *                                        layout doesn't move)
 *   $FA4010  SHARED_VARIABLES    240 B  (60 indexed 4-byte slots,
 *                                        app-free).
 *   $FA4100  AUDIO_BUFFER        1 KB  (beeper samples, see below)
 *   $FA4500  AY block            32 B  (the 128's AY registers for the
 *                                        YM, see CART_AY_OFFSET)
 *   $FA4520  SPEAKER              2 B  (TT internal speaker on/off, see
 *                                        CART_SPEAKER_OFFSET)
 *   $FA4522  BORDER               2 B  (border colour, see
 *                                        CART_BORDER_OFFSET)
 *   $FA4524  (free)                    up to the RP-only .cart_app_free
 *                                        section at $FA4800
 *   $FAA000  FRAMEBUFFER          24 KB (the 256x192 picture, 4 bpp)
 *   $FAFFFF  end of region
 */
#define CART_CARTRIDGE_CODE_SIZE         0x4000  /* 16 KB cart-image budget */
#define CART_SHARED_BLOCK_OFFSET         CART_CARTRIDGE_CODE_SIZE
#define CART_CMD_SENTINEL_OFFSET         CART_SHARED_BLOCK_OFFSET
#define CART_FB_FRAME_COUNTER_OFFSET     (CART_SHARED_BLOCK_OFFSET + 0x0C)
#define CART_SHARED_VARIABLES_OFFSET     (CART_SHARED_BLOCK_OFFSET + 0x10)
#define CART_SHARED_VARIABLES_SLOTS      60      /* 240 bytes total */

/* 16-entry ST palette published by the RP, applied by the m68k VBL
 * handler to $FFFF8240..$FFFF825E each frame. Format: 16 contiguous
 * 16-bit words. Each word is the standard ST 9-bit palette format
 * 0000.0RRR.0GGG.0BBB. uint16_t writes are transparent across the
 * cart-bus byte-swap so the RP can write the m68k-observable word
 * value directly.
 *
 * Lives inside SHARED_VARIABLES (slots 12..19 = offsets +0x30..0x4F
 * = absolute $FA4040..$FA405F). Apps that don't want RP-driven
 * palette publishing can leave the slot at zeros (= black palette
 * = all-black screen) and write $FFFF8240 from their own m68k code
 * instead. */
#define CART_PALETTE_OFFSET                                                   \
  (CART_SHARED_VARIABLES_OFFSET + (12 * 4))      /* $4040 */
#define CART_PALETTE_ENTRIES             16
#define CART_PALETTE_SIZE                (CART_PALETTE_ENTRIES * 2)  /* 32 B */

/* Audio sample buffer. With DMA sound, up to 512 signed bytes from its
 * start, which the m68k copies out each VBL. Without, (vA, vB) pairs of
 * YM volumes that the m68k's Timer-B handler plays in place, from two
 * banks CART_AUDIO_YM_BANK_BYTES apart: it changes bank every VBL and
 * tells the RP which one it is on (the YM tick windows, audio.c), so the
 * RP always refills the one that is not playing. */
#define CART_AUDIO_BUFFER_OFFSET                                              \
  (CART_SHARED_VARIABLES_OFFSET + (CART_SHARED_VARIABLES_SLOTS * 4))
#define CART_AUDIO_BUFFER_SIZE           1024
#define CART_AUDIO_YM_BANK_BYTES         0x200  /* YM_BANK_BYTES in userfw.s */

/* APP_FREE arena starts after the audio buffer. */
#define CART_APP_FREE_OFFSET                                                  \
  (CART_AUDIO_BUFFER_OFFSET + CART_AUDIO_BUFFER_SIZE)

/* AY block ($FA4500): the Spectrum 128's AY registers as the ST's YM
 * should play them, published by the RP once per frame (zxemu.c
 * zx_ay_publish) and copied into the YM by the m68k at its next VBL
 * (userfw.s ufw_ay_apply). 16 words; a register's value is the low byte
 * of its word.
 *   word 0      ACTIVE  1: the AY owns the YM (plain ST: beeper DAC off)
 *   word 1      R13SEQ  bumped on every envelope-shape (R13) write:
 *                       writing R13 restarts the envelope, so the m68k
 *                       only writes it when this moves
 *   words 2-15  R0-R13
 * Must match AY_BLOCK_ADDR in userfw.s, and stay below the RP-only
 * .cart_app_free section (offset $4800, memmap_rp.ld). */
#define CART_AY_OFFSET                   CART_APP_FREE_OFFSET   /* $4500 */
#define CART_AY_ACTIVE_WORD              0
#define CART_AY_R13SEQ_WORD              1
#define CART_AY_REGS_WORD                2
#define CART_AY_SIZE                     32

/* TT internal speaker ($FA4520): one word, the menu's TT speaker setting,
 * published by the RP every frame (zxemu.c): 0 = off, 1 = on. Zero, as
 * the erased region starts, is off, the default. On a TT only, the m68k
 * applies it at its next VBL by switching bit 6 of the YM's port A
 * (userfw.s ufw_speaker_apply). Must match SPEAKER_ADDR in userfw.s, and
 * stay below the RP-only .cart_app_free section. */
#define CART_SPEAKER_OFFSET              (CART_AY_OFFSET + CART_AY_SIZE)  /* $4520 */

/* The Spectrum's border ($FA4522): one word, the palette index (0-15) of
 * the 32 pixels either side of the picture and the 4 rows above and below
 * it. Published by the RP with every frame; the m68k fills each of its
 * two screen pages when that page's border is not this colour (userfw.s
 * ufw_border). Must match BORDER_ADDR in userfw.s, and stay below the
 * RP-only .cart_app_free section. */
#define CART_BORDER_OFFSET               (CART_SPEAKER_OFFSET + 2)  /* $4522 */

/* Tag a buffer into the .cart_app_free linker section -- the unused
 * RAM between APP_FREE and the framebuffer inside the shared region
 * (see memmap_rp.ld), reclaimed so the 192 KB main RAM region can hold
 * the RAM-resident Z80 decoder. Mirrors the pico-sdk __scratch_x()
 * idiom. The section is NOLOAD: nothing here is zero-inited by the
 * CRT, so only park buffers first touched after emul_start() has
 * called ERASE_FIRMWARE_IN_RAM(), and never anything a pre-main
 * consumer (newlib, settings, stdio) relies on being zeroed.
 * emul_start() verifies the section stays inside the hole at boot. */
#define __cart_app_free(name) \
  __attribute__((section(".cart_app_free." name)))

/* ---------------------------------------------------------------------
 * Framebuffer: the Spectrum's 256x192 picture only, ST low-res planar,
 * 128 bytes a row, flush against the top of the 64 KB region. The border
 * around it is not here: it is one colour, so the m68k fills it in itself
 * when CART_BORDER_OFFSET says it has changed. That is a fifth less for
 * the m68k to copy every VBL, which is the time an Xpad driver needs on a
 * plain ST (see AGENTS.md, "Framebuffer pipeline").
 *
 * The m68k's FBDRV_INLINE macro reads this from offset 0 upwards, twelve
 * longwords (48 bytes) at a time, and stores each group with a predec
 * MOVEM, so the groups land on the screen from the END of the picture to
 * its START. Rows are therefore stored bottom row first, and within a row
 * the groups are reversed too: bytes 80-127 of the row, then 32-79, then
 * 0-31 (eight longwords), each group's own bytes in natural order.
 *
 * fb_row() and fb_row_group() in fb.h are the only code that knows this.
 * Must match FB_PIC_* and UFW_FB_SRC in target/atarist/src/userfw.s. */
#define CART_FB_PIC_WIDTH             256
#define CART_FB_PIC_ROWS              192
#define CART_FB_PIC_ROW_BYTES         (CART_FB_PIC_WIDTH / 2)   /* 4 bpp */
#define CART_FRAMEBUFFER_SIZE         (CART_FB_PIC_ROWS * CART_FB_PIC_ROW_BYTES)
#define CART_FRAMEBUFFER_OFFSET       (0x10000 - CART_FRAMEBUFFER_SIZE)  /* $A000 */
#define CART_REGION_END               0x10000  /* 64 KB shared region top */

/* RP→m68k command sentinel values. The m68k polls the longword at
 * CART_CMD_SENTINEL_OFFSET; non-zero values steer it out of the
 * userfw loop or the bootstrap dispatcher. Must match the m68k-side
 * equs in target/atarist/src/main.s. */
#define CART_CMD_NOP        0u
#define CART_CMD_RESET      1u
#define CART_CMD_BOOT_GEM   2u
#define CART_CMD_START      4u

/* The cart bus byte-swaps WITHIN each 16-bit word: RP stores LE,
 * m68k reads BE, and the swap makes that transparent for uint16_t.
 * For uint32_t, m68k's BE long-read is two word reads in (high, low)
 * order, but the two 16-bit halves stay in their RP-LE positions --
 * so m68k sees the halves SWAPPED.
 *
 * For exact-value RP→m68k longword protocols (CMD_MAGIC_SENTINEL,
 * etc.) the RP must store the half-swapped value so the m68k's
 * move.l observes the intended uint32_t. Protocols that only care
 * about inequality (the FB dirty-frame counter is the canonical
 * example) don't need this -- both sides see distinct values for
 * distinct writes regardless of the swap. */
static inline uint32_t cart_asM68kLong(uint32_t v) {
  return (v << 16) | (v >> 16);
}

#endif /* CART_SHARED_H */
