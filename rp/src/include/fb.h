/**
 * File: fb.h
 * Description: Framebuffer module — owns the single 24 KB cartridge
 *              framebuffer the m68k reads each VBL.
 *
 * Single-FB design: there is exactly one framebuffer in
 * the shared region (`$FAA000`, 24 KB, 256x192x4bpp: the picture without
 * its border). Double-buffering happens on the ST side; the RP just
 * writes into this one buffer.
 *
 * The RP writes ST planar data straight into it (no chunky buffer, no
 * planar scratch copy): call fb_wait_vbl(), then write rows through
 * fb_row() and fb_row_group(), bottom rows first (see fb_wait_vbl for
 * why).
 */

#ifndef FB_H
#define FB_H

#include <stdbool.h>
#include <stdint.h>

#include "cart_shared.h"

#ifdef __cplusplus
extern "C" {
#endif

struct FB_MODE {
  unsigned short h_pixels;
  unsigned short v_pixels;
  unsigned char color_bits; /* bits per pixel */
};

/* Mirrors md-sprites-demo's VGA_SCREEN but with a single framebuffer
 * pointer instead of A/B/current/hidden (we don't keep a back buffer in
 * cartridge). */
struct FB_SCREEN {
  unsigned int *framebuffer;
  uint16_t width;
  uint16_t height;
  uint8_t color_bits;
  uint8_t _pad;
};

extern struct FB_SCREEN fb_screen;

/* The Spectrum's picture, 256x192 at 4 bpp. Defined in fb.c. */
extern const struct FB_MODE fb_mode_picture;

/**
 * @brief Populate `fb_screen` from a mode descriptor and launch the
 *        Core 1 job worker (fb_core1.h).
 *
 * @return 0 on success, -1 if `mode` is NULL.
 */
int fb_init(const struct FB_MODE *mode);

/** @brief Fill the cartridge framebuffer with 0xFF (palette index 15
 *         everywhere). */
void fb_clear(void);

/** @brief Block until the m68k has finished copying the cart
 *         framebuffer to the ST screen (its VBLSYNC ack, a cart-bus read
 *         at $FB8400), pacing the caller to the 50 Hz VBL.
 *
 *         On return the cart FB is free: the m68k does not read it again
 *         until the next VBL. Its next blit then reads it from offset 0
 *         upward over most of the frame, and cart offset 0 holds the
 *         picture's BOTTOM row, so it copies the picture bottom-up.
 *         Writing bottom rows first keeps the RP ahead of it even when
 *         the writes run past the VBL. A ~60 ms timeout (safety
 *         net for "m68k not running", e.g. at boot) keeps the RP from
 *         hanging. The ROM3 ring is drained while waiting, so IKBD stays
 *         live. */
void fb_wait_vbl(void);

/** @brief True once the m68k has copied a VBL's picture, so the ST is
 *         running userfw. Before that it is still booting, or at the
 *         desktop. */
bool fb_st_running(void);

/** @brief Drain the ROM3 commemul ring once, routing each captured
 *         sample to the IKBD demux, the VBL frame-sync detector and the
 *         audio report windows. Call from the main loop in place of a
 *         bare commemul_poll(); fb_wait_vbl() also calls it while
 *         waiting. */
void fb_pump_rom3(void);

/* ---------------------------------------------------------------------
 * Writing the picture. The cart FB holds it bottom row first, and each
 * row in three groups in reverse order (see "Framebuffer" in
 * cart_shared.h); these two hide that.
 *
 * A row is 16 groups of 16 pixels, left to right. Each is written as two
 * 32-bit stores, plane 0 | plane 1 << 16 and then plane 2 | plane 3 << 16,
 * each plane a uint16 whose bit 15 is the leftmost pixel. The cart bus
 * presents each uint16 as the ST's big-endian word, so no byte swapping
 * is needed.
 * ------------------------------------------------------------------- */

/* Picture row `y` (0 = top). */
static inline uint32_t *fb_row(uint32_t y) {
  return (uint32_t *)fb_screen.framebuffer +
         (CART_FB_PIC_ROWS - 1u - y) * (CART_FB_PIC_ROW_BYTES / 4u);
}

/* The two longwords of its 16-pixel group `g` (0 = leftmost). */
static inline uint32_t *fb_row_group(uint32_t *row, uint32_t g) {
  return row + 2u * (g < 4u ? 12u + g : g < 10u ? 2u + g : g - 10u);
}

#ifdef __cplusplus
}
#endif

#endif /* FB_H */
