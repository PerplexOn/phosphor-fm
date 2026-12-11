/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM (from Tapform FM): the screen on another device ("mirror"). Phosphor FM answers the parameter
 * stream (its own: the HD viewer renders the picture itself, see app/pf_synth.h) and the row format.
 *   viewer -> FM-1   F0 7D 'F' 'S' 30 F7      hello, parameters (31: the same), about once a second
 *   FM-1 -> viewer   F0 7D 'F' 'S' 32 ...  F7 the synth state, every logical frame (pf_pack)
 * The formats below are the platform's (Tapform FM, Quantum FM):
 *
 * Two formats. The cell format (Tapform's own, the viewer page's first choice): the 16 x 16 cells themselves,
 * 3 bytes each, so a whole picture is under 1 KB:
 *   viewer -> FM-1   F0 7D 'F' 'S' 20 F7      hello, cells (21: all cells again), about once a second
 *   FM-1 -> viewer   F0 7D 'F' 'S' 22 i_lo i_hi count {r g b} F7
 *                        cells i.. (count 1..64, row by row from the top left), 5 bits a colour (0..31, linear
 *                        LED level; the FM-1 lifts it by x^0.62 for the screen; 0 0 0 = a dark cell)
 *                    F0 7D 'F' 'S' 23 F7      the picture is whole: show it
 * And the row format of pfkellogg's FM-1 Mirror (github.com/pfkellogg/fm1-mirror), so its apps and older viewers
 * show Tapform too (slower: the screen's pixels, run-length coded):
 *   viewer -> FM-1   F0 7D 'F' 'S' 00 F7      hello (01: the whole screen again)
 *   FM-1 -> viewer   F0 7D 'F' 'S' 01 y_lo y_hi x_lo x_hi {count c0 c1 c2} F7
 *                        one row: runs of a count (1..127) and an RGB565 colour as 7 + 7 + 2 bits
 * Both:              F0 7D 'F' 'L' 01 F7  ->  F0 7D 'F' 'L' 01 "TAPFORM FM 1.0" 00 F7
 * PlayLoop's 1-bit fast hello (10 / 11) gets no answer: a viewer falls back to the row format after 3 s.
 * Everything goes out for 3 s after each hello. Pure functions here (the host test builds them); the FM-1 glue
 * is in fm1_main.c. */
#ifndef FM1_MIRROR_H
#define FM1_MIRROR_H
#include <stdint.h>

#define MIR_W 240u
#define MIR_ROW_MAX (10u + MIR_W * 4u)          /* every pixel its own run */
#define MIR_HOLD_MS 3000u
#define MIR_CELLS_MAX 64u                       /* cells per message */

enum { MIR_NONE, MIR_HELLO, MIR_HELLO_ALL, MIR_SOUND, MIR_INFO, MIR_FAST, MIR_FAST_ALL, MIR_CELLS, MIR_CELLS_ALL, MIR_PARAMS };

/* a received SysEx frame (the bytes between F0 and F7): which request, or MIR_NONE (not ours) */
static int mir_parse(const uint8_t *p, uint32_t n)
{
    if (n != 4u || p[0] != 0x7Du || p[1] != 'F') return MIR_NONE;
    if (p[2] == 'S')
        return p[3] == 0u ? MIR_HELLO : p[3] == 1u ? MIR_HELLO_ALL : p[3] == 2u ? MIR_SOUND :
               p[3] == 0x10u ? MIR_FAST : p[3] == 0x11u ? MIR_FAST_ALL :
               p[3] == 0x20u ? MIR_CELLS : p[3] == 0x21u ? MIR_CELLS_ALL :
               p[3] == 0x30u || p[3] == 0x31u ? MIR_PARAMS : MIR_NONE;
    if (p[2] == 'L' && p[3] == 1u) return MIR_INFO;
    return MIR_NONE;
}

/* one row of RGB565 pixels, x0..x1, as a row message (pfkellogg's format); returns its length */
static uint32_t mir_encode_row565(uint8_t *m, const uint16_t *row, uint32_t y, uint32_t x0, uint32_t x1)
{
    uint32_t n = 0, x = x0, end = x1 + 1u;
    m[n++] = 0xF0u; m[n++] = 0x7Du; m[n++] = 'F'; m[n++] = 'S'; m[n++] = 1u;
    m[n++] = (uint8_t)(y & 127u); m[n++] = (uint8_t)(y >> 7);
    m[n++] = (uint8_t)(x & 127u); m[n++] = (uint8_t)(x >> 7);
    if (end > MIR_W) end = MIR_W;
    while (x < end) {
        uint16_t c = row[x];
        uint32_t run = 1;
        while (x + run < end && run < 127u && row[x + run] == c) run++;
        m[n++] = (uint8_t)run;
        m[n++] = (uint8_t)(c & 127u);
        m[n++] = (uint8_t)((c >> 7) & 127u);
        m[n++] = (uint8_t)(c >> 14);
        x += run;
    }
    m[n++] = 0xF7u;
    return n;
}

/* the answer to MIR_INFO: the firmware's name (ASCII, 7-bit), 0, F7; returns its length */
static uint32_t mir_encode_info(uint8_t *m, const char *name, uint32_t max)
{
    uint32_t n = 0;
    m[n++] = 0xF0u; m[n++] = 0x7Du; m[n++] = 'F'; m[n++] = 'L'; m[n++] = 1u;
    while (*name && n + 2u < max) m[n++] = (uint8_t)(*name++ & 127);
    m[n++] = 0u;
    m[n++] = 0xF7u;
    return n;
}

/* cells i..i+count-1 (r << 10 | g << 5 | b each); returns the length (at most 9 + 3 * MIR_CELLS_MAX) */
static uint32_t mir_encode_cells(uint8_t *m, const uint16_t *cells, uint32_t i, uint32_t count)
{
    uint32_t n = 0, k;
    if (count > MIR_CELLS_MAX) count = MIR_CELLS_MAX;
    m[n++] = 0xF0u; m[n++] = 0x7Du; m[n++] = 'F'; m[n++] = 'S'; m[n++] = 0x22u;
    m[n++] = (uint8_t)(i & 127u); m[n++] = (uint8_t)(i >> 7);
    m[n++] = (uint8_t)count;
    for (k = 0; k < count; k++) {
        uint16_t c = cells[i + k];
        m[n++] = (uint8_t)((c >> 10) & 31u);
        m[n++] = (uint8_t)((c >> 5) & 31u);
        m[n++] = (uint8_t)(c & 31u);
    }
    m[n++] = 0xF7u;
    return n;
}

static uint32_t mir_cells_end(uint8_t *m)
{
    m[0] = 0xF0u; m[1] = 0x7Du; m[2] = 'F'; m[3] = 'S'; m[4] = 0x23u; m[5] = 0xF7u;
    return 6u;
}

#endif
