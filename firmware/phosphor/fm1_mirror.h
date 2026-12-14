/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the screen on another device ("mirror"). Phosphor FM answers the parameter
 * stream (its own: the HD viewer renders the picture itself, see app/pf_synth.h) and the row format.
 *   viewer -> FM-1   F0 7D 'F' 'S' 30 F7      hello, parameters (31: the same), about once a second
 *   FM-1 -> viewer   F0 7D 'F' 'S' 32 ...  F7 the synth state, every logical frame (pf_pack)
 * The formats below are the platform's:
 *
 * Two formats. The cell format (for colour-grid firmwares, the viewer page's first choice): the 16 x 16 cells themselves,
 * 3 bytes each, so a whole picture is under 1 KB:
 *   viewer -> FM-1   F0 7D 'F' 'S' 20 F7      hello, cells (21: all cells again), about once a second
 *   FM-1 -> viewer   F0 7D 'F' 'S' 22 i_lo i_hi count {r g b} F7
 *                        cells i.. (count 1..64, row by row from the top left), 5 bits a colour (0..31, linear
 *                        LED level; the FM-1 lifts it by x^0.62 for the screen; 0 0 0 = a dark cell)
 *                    F0 7D 'F' 'S' 23 F7      the picture is whole: show it
 * And the row format of pfkellogg's FM-1 Mirror (github.com/pfkellogg/fm1-mirror), so its apps and older viewers
 * show the screen too (slower: the screen's pixels, run-length coded):
 *   viewer -> FM-1   F0 7D 'F' 'S' 00 F7      hello (01: the whole screen again)
 *   FM-1 -> viewer   F0 7D 'F' 'S' 01 y_lo y_hi x_lo x_hi {count c0 c1 c2} F7
 *                        one row: runs of a count (1..127) and an RGB565 colour as 7 + 7 + 2 bits
 * Both:              F0 7D 'F' 'L' 01 F7  ->  F0 7D 'F' 'L' 01 "PHOSPHOR FM 1.1" 00 F7
 * The scenes (the HD page's SCENES; a value is a float's 32 bits as 5 bytes of 7, low first, so it comes back exact):
 *   viewer -> FM-1   F0 7D 'F' 'P' 01 F7      send me the scenes
 *   FM-1 -> viewer   F0 7D 'F' 'P' 02 k flags np {v0..v4} x np F7
 *                        one each: k 0..7 the stored scenes, 7F the knobs now; flags bit 0: stored by hand
 *   viewer -> FM-1   F0 7D 'F' 'P' 03 k np {v0..v4} x np F7
 *                        k 0..7: store it in that place (in the flash), 7F: play it now (nothing is stored)
 *   FM-1 -> viewer   F0 7D 'F' 'P' 04 k rc F7 rc 0 done, 1 no free sector, 2 save failed, 3 refused
 * np is the sender's count of values (PF_PARAMS order): a file of another build keeps the values both know.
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

/* the scenes */
#define MIR_SC_MAX 64u                          /* values per scene message (PF_NP is 51) */
#define MIR_SC_LEN(np) (9u + 5u * (np))        /* a whole 02 or 03 message, F0..F7 */

static int mir_sc_ask(const uint8_t *p, uint32_t n)   /* F0 7D 'F' 'P' 01 F7 (between F0 and F7) */
{
    return n == 4u && p[0] == 0x7Du && p[1] == 'F' && p[2] == 'P' && p[3] == 1u;
}

static uint32_t mir_sc_bits(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 7 | (uint32_t)b[2] << 14 | (uint32_t)b[3] << 21 | (uint32_t)(b[4] & 15u) << 28;
}

static float mir_sc_float(const uint8_t *b)
{
    union { uint32_t u; float f; } x;
    x.u = mir_sc_bits(b);
    return x.f;
}

/* a scene for the viewer (02); returns its length (MIR_SC_LEN(np)) */
static uint32_t mir_encode_scene(uint8_t *m, uint32_t k, uint32_t flags, const float *v, uint32_t np)
{
    uint32_t n = 0, i;
    if (np > MIR_SC_MAX) np = MIR_SC_MAX;
    m[n++] = 0xF0u; m[n++] = 0x7Du; m[n++] = 'F'; m[n++] = 'P'; m[n++] = 2u;
    m[n++] = (uint8_t)(k & 127u); m[n++] = (uint8_t)(flags & 127u); m[n++] = (uint8_t)np;
    for (i = 0; i < np; i++) {
        union { float f; uint32_t u; } x;
        x.f = v[i];
        m[n++] = (uint8_t)(x.u & 127u); m[n++] = (uint8_t)((x.u >> 7) & 127u); m[n++] = (uint8_t)((x.u >> 14) & 127u);
        m[n++] = (uint8_t)((x.u >> 21) & 127u); m[n++] = (uint8_t)(x.u >> 28);
    }
    m[n++] = 0xF7u;
    return n;
}

/* a scene from the viewer (03, the bytes between F0 and F7): its place k, the values into v (at most max);
 * returns how many, or -1 (not one) */
static int mir_decode_scene(const uint8_t *p, uint32_t n, uint32_t *k, float *v, uint32_t max)
{
    uint32_t np, i;
    if (n < 6u || p[0] != 0x7Du || p[1] != 'F' || p[2] != 'P' || p[3] != 3u) return -1;
    np = p[5];
    if (np > MIR_SC_MAX || n != 6u + 5u * np) return -1;
    *k = p[4];
    if (np > max) np = max;
    for (i = 0; i < np; i++) v[i] = mir_sc_float(p + 6u + 5u * i);
    return (int)np;
}

static uint32_t mir_encode_scene_rc(uint8_t *m, uint32_t k, uint32_t rc)
{
    m[0] = 0xF0u; m[1] = 0x7Du; m[2] = 'F'; m[3] = 'P'; m[4] = 4u; m[5] = (uint8_t)(k & 127u); m[6] = (uint8_t)(rc & 127u); m[7] = 0xF7u;
    return 8u;
}

#endif
