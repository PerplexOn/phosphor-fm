/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the intro (pf_splash.c). */
#ifndef PF_SPLASH_H
#define PF_SPLASH_H
#include <stdint.h>

void pf_splash_start(uint32_t ms);
int pf_splash_active(void);
int pf_splash_update(uint32_t ms, int any_key);         /* a new picture of it (1), or it is over (0) */
void pf_splash_leds(uint8_t *leds, int nbtn, const uint8_t *wk);
void pf_splash_rows(uint16_t *out, int y0, int n);      /* RGB565, 240 pixels a row */

#endif
