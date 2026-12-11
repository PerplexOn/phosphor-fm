/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the video synthesizer itself. An analog-style signal path, computed per pixel:
 *
 *   space (symmetry fold, scale, warp)
 *     -> OSC C (its phase modulated by the last picture's brightness: the loop)
 *     -> OSC B (modulated by C) -> OSC A (modulated by B)
 *     -> mixer (ADD, MULTIPLY, DIFFERENCE, MAX) -> contrast, posterize -> colorizer (cosine palette)
 *     -> keyed over the feedback (the last picture zoomed, rotated, shifted, hue-turned, decaying)
 *
 * pf_vs_t is the whole picture state of one frame: what the FM-1 renders and what it sends to the HD viewer
 * (PerplexOn/fm1-mirror, phosphor.html), which renders the same maths in WebGL. The viewer's GLSL follows this
 * file and pf_synth.c line by line; any change here goes there too (and PF_PACK_VERSION goes up).
 *
 * Coordinates: p = (x, y) with the shorter screen side spanning -1..1, y up, (0, 0) the centre. Per-frame values
 * (fb_*) are for one logical frame, PF_FPS a second; a render that covers n frames applies them n times. */
#ifndef PF_SYNTH_H
#define PF_SYNTH_H
#include <stdint.h>

#define PF_FPS 62.5f                     /* logical frames a second (the app runs every 16 ms) */
#define PF_RES 120                       /* the FM-1's internal picture, PF_RES x PF_RES, shown doubled */
#define PF_NOSC 3

enum { SH_SINE, SH_TRI, SH_SAW, SH_SQUARE, PF_NSHAPE };
enum { GE_LINES, GE_RINGS, GE_SPOKES, GE_CHECKER, PF_NGEOM };
enum { MX_ADD, MX_MULT, MX_DIFF, MX_MAX, PF_NMIX };
enum { FB_MAX, FB_ADD, FB_MIX, PF_NFBMODE };
enum { SY_OFF, SY_MIRROR_X, SY_MIRROR_XY, SY_KALEIDO, PF_NSYM };

typedef struct pf_vs {
    /* the oscillators: A = 0, B = 1, C = 2 */
    uint8_t shape[PF_NOSC], geom[PF_NOSC];
    float freq[PF_NOSC];                 /* cycles across the screen, 0.25..48 */
    float angle[PF_NOSC];                /* turns, 0..1 */
    float phase[PF_NOSC];                /* turns, 0..1 */
    float mod[PF_NOSC];                  /* phase modulation depth, 0..1 (= 0..2 cycles) */
    float level[PF_NOSC];                /* 0..1 */
    float width[PF_NOSC];                /* the wave's skew / pulse width, 0.02..0.98 (0.5 = symmetric) */
    /* mixer and colorizer */
    uint8_t mix;
    uint8_t poster;                      /* 0 = off, else 2..16 levels */
    float contrast;                      /* 0..4, 1 = as is */
    float hue;                           /* turns, 0..1 */
    float spread;                        /* how far the palette runs over the brightness, 0..3 */
    float sat;                           /* 0..1 */
    float bright;                        /* 0..2 */
    /* feedback, per logical frame */
    uint8_t fbmode;
    float fb_amt;                        /* MAX/ADD: decay a frame; MIX: how much of the old stays; 0..1 */
    float fb_zoom;                       /* 0.92..1.08 (> 1: the picture grows) */
    float fb_rot;                        /* turns, -0.01..0.01 */
    float fb_dx, fb_dy;                  /* -0.02..0.02 (screen units) */
    float fb_hue;                        /* turns, -0.03..0.03 */
    float fb_key;                        /* 0 = the new picture everywhere, else only where brighter than this */
    /* space */
    uint8_t sym;
    float scale;                         /* 0.25..4 */
    float warp;                          /* 0..1 */
    float warp_ph;                       /* turns, 0..1 */
    float scan;                          /* scanlines, 0..1 (display only) */
    uint8_t invert;                      /* display only */
    uint8_t clear;                       /* the feedback starts black this frame */
} pf_vs_t;

/* ------------------------------------------------------------------ the parameter stream (HD viewer) */
/*   viewer -> FM-1   F0 7D 'F' 'S' 30 F7   hello (about once a second): send the state
 *   FM-1 -> viewer   F0 7D 'F' 'S' 32 ver f_lo f_hi {v_lo v_hi} x PF_NFIELD F7
 *     ver = PF_PACK_VERSION; f = the logical frame number (14 bit, wraps); each field 14 bit (7 + 7), in the order
 *     of pf_fields(): a float as (v - lo) / (hi - lo) * 16383, a byte as itself. */
#define PF_PACK_VERSION 1
enum { PF_F_FLOAT, PF_F_BYTE };
typedef struct { uint16_t off; uint8_t kind; float lo, hi; } pf_field_t;
int pf_fields(const pf_field_t **f);                       /* returns the count */
#define PF_PACK_MAX 200u
uint32_t pf_pack(uint8_t *m, const pf_vs_t *s, uint32_t frame);   /* returns the length */
int pf_unpack(pf_vs_t *s, uint32_t *frame, const uint8_t *m, uint32_t n);   /* the host test; 1 = ok */

/* ------------------------------------------------------------------ rendering on the FM-1 */
void pf_synth_reset(void);                                 /* black feedback */
/* the next internal picture from s, covering n logical frames (n >= 1: the feedback applied n times) */
void pf_synth_frame(const pf_vs_t *s, int n);   /* begin + work(all) + show */
/* the same in pieces: the main loop stays free while a picture is computed (the controls, the HD viewer's
 * states at 62.5 a second). The shown picture is untouched until pf_synth_show. */
void pf_synth_begin(const pf_vs_t *s, int n);
int pf_synth_work(int rows);
void pf_synth_show(void);
/* n rows from y0 of the 240 x 240 screen (the internal picture doubled, scanlines, invert), RGB565 */
void pf_synth_rows(uint16_t *out, int y0, int n, int w);

#endif
