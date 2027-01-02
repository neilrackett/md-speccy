/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: logo.c
 * Description: The nr_ logo, typed in before the menu. See logo.h.
 *
 * The artwork and the timing are nr_logo.c's, which the author's other ST
 * games have: "_", "n_", "nr_", then the cursor blinks. That one is for a
 * program on the ST, where it changes colours alone; here it is drawn
 * afresh for every frame, as the menu is, so every screen mode has it.
 */

#include "logo.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "fb.h"
#include "ikbd.h"
#include "palette.h"
#include "pico/time.h"
#include "xpadin.h"

/* A digit is a square of that part. The cursor is first under where the n
 * goes, then under the r, so it shares a square with each. */
#define LOGO_W 17
#define LOGO_SQUARE 6
#define LOGO_Y 81
static const char s_logo[5][LOGO_W + 1] = {
    "11111.44444......",
    "1...1.4..........",
    "1...1.4..........",
    "1...1.4..........",
    "23332.56666.77777"};

/* The same with a digit a pixel. */
#define URL_W 59
#define URL_Y 187
static const char s_url[5][URL_W + 1] = {
    "8.8.888.888.8...88...8...88.8.8.888.888.888......88..8..8.8",
    "888.8....8..8...8.8.8.8.8...8.8.8....8...8......8...8.8.888",
    "888.88...8..8...88..888.8...88..88...8...8......8...8.8.888",
    "888.8....8..8...8.8.8.8.8...8.8.8....8...8......8...8.8.8.8",
    "8.8.888.888.888.8.8.8.8..88.8.8.888..8...8...8...88..8..8.8"};

/* What is lit, a bit a part. */
#define N (1u << 1 | 1u << 2)
#define CURSOR_1 (1u << 2 | 1u << 3)
#define R (1u << 4 | 1u << 5)
#define CURSOR_2 (1u << 5 | 1u << 6)
#define CURSOR_3 (1u << 7)
#define URL (1u << 8)

/* Each step, and how long it lasts: three seconds in all. */
static const struct {
  uint16_t lit, ms;
} s_steps[] = {
    {URL | CURSOR_1, 500},
    {URL | N | CURSOR_2, 300},
    {URL | N | R | CURSOR_3, 300},
    {URL | N | R, 400},
    {URL | N | R | CURSOR_3, 400},
    {URL | N | R, 400},
    {URL | N | R | CURSOR_3, 700},
};
#define STEPS (sizeof(s_steps) / sizeof(s_steps[0]))

/* In the Spectrum's palette, less the second of its two blacks. */
enum { BLACK = 0, GREY = 8, WHITE = 15 };

static void square(int x, int y, int size, int pen) {
  for (int j = 0; j < size; j++) {
    uint32_t *const row = fb_row((uint32_t)(y + j));
    for (int i = x; i < x + size; i++) {
      uint32_t *const group = fb_row_group(row, (uint32_t)i >> 4);
      const uint32_t bit = 0x8000u >> (i & 15);
      if (pen & 1) group[0] |= bit;
      if (pen & 2) group[0] |= bit << 16;
      if (pen & 4) group[1] |= bit;
      if (pen & 8) group[1] |= bit << 16;
    }
  }
}

static void stamp(const char *art, int w, int size, int y, int pen,
                  unsigned lit) {
  const int x = (CART_FB_PIC_WIDTH - w * size) / 2;
  for (int j = 0; j < 5; j++, art += w + 1)
    for (int i = 0; i < w; i++)
      if (art[i] != '.' && (lit >> (art[i] - '0') & 1u))
        square(x + i * size, y + j * size, size, pen);
}

static void stamp_all(unsigned lit) {
  stamp(s_logo[0], LOGO_W, LOGO_SQUARE, LOGO_Y, WHITE, lit);
  stamp(s_url[0], URL_W, 1, URL_Y, GREY, lit);
}

/* One frame of it, once the ST has copied the last. */
static void draw(unsigned lit) {
  fb_wait_vbl();
  memset(fb_screen.framebuffer, 0, CART_FRAMEBUFFER_SIZE);
  stamp_all(lit);
}

/* Everything held down, a bit each. */
static uint32_t buttons(void) {
  uint16_t pad = 0;
  (void)xpadin_get(&pad); /* left at 0 with no pad */
  return pad | (uint32_t)ikbd_get_joystick() << 16;
}

static bool key_pressed(void) {
  fb_pump_rom3();
  ikbd_pump();
  bool pressed = false;
  ikbd_key_event_t k;
  while (ikbd_pop_key(&k)) pressed |= k.is_press;
  return pressed;
}

void logo_show(void) {
  /* The ST may still be booting, or at the desktop until MD/Speccy is run
   * from there: it is for whoever is looking. */
  while (!fb_st_running()) fb_pump_rom3();

  palette_set_entry(GREY, PALETTE_RGB(3, 3, 3));
  uint32_t held = buttons(), since = time_us_32();
  for (unsigned step = 0; step < STEPS;) {
    draw(s_steps[step].lit);
    if (key_pressed()) break;
    const uint32_t was = held;
    held = buttons();
    if (held & ~was) break;
    if (time_us_32() - since >= s_steps[step].ms * 1000u) {
      since = time_us_32();
      step++;
    }
  }

  /* Black until any button has been let go, or it would be the menu's too;
   * but not for ever, should one be stuck. */
  since = time_us_32();
  do {
    draw(0);
    (void)key_pressed();
  } while (buttons() != 0u && time_us_32() - since < 1000000u);

  /* Black again, once the ST has the black frame. */
  fb_wait_vbl();
  palette_set_entry(GREY, PALETTE_RGB(0, 0, 0));
}
