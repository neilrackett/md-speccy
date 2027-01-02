/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: logo.h
 * Description: The nr_ logo, typed in before the menu.
 */

#ifndef LOGO_H
#define LOGO_H

#ifdef __cplusplus
extern "C" {
#endif

/* Wait for the ST to run MD/Speccy, show the logo for three seconds or until
 * a key or a button is pressed, and leave the screen black. Call it once everything else
 * is up, just before the main loop. */
void logo_show(void);

#ifdef __cplusplus
}
#endif

#endif /* LOGO_H */
