/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the video synthesizer itself, a beam engine. The picture is drawn by a simulated electron beam:
 *
 *   four oscillators (X, Y, Z = brightness gate, MOD = FM and depth) and a scan (VECTOR, RASTER, POLAR, GRID) make
 *   the beam's path; a field (LINES, RINGS, SPOKES, CHECKER) bends and lights its lines; copies (symmetry, mirror,
 *   echoes) and a turn in 3D multiply it; the yoke (a spring and damper) makes the beam overshoot and ring on sharp
 *   turns; the light is the time it dwells (slow is bright); the phosphor flashes and glows on (persistence), burns
 *   in, is fed back on itself (zoom, turn, shift); the tube (P31, P7, P4, P22) gives the light its colour, its glow,
 *   its sag with the load, the glass's curve.
 *
 * pf_vs_t is one frame's state: the patch (PF_NP values, in the order of PF_PARAMS), the scene's time, the input's
 * level, highs, kick and waveform, the degauss coil. The FM-1 renders it at PF_RES x PF_RES; the HD viewer
 * (viewer/index.html, fm1-mirror phosphor.html) receives it and draws the same path in WebGL at the screen's size.
 * Both follow viewer/beam.html, the design prototype; keep the three in step (PF_PACK_VERSION guards the format).
 *
 * Coordinates: the beam's (x, y) span -1..1, y up, (0, 0) the centre. */
#ifndef PF_SYNTH_H
#define PF_SYNTH_H
#include <stdint.h>

#define PF_FPS 62.5f                     /* logical frames a second (the app runs every 16 ms) */
#define PF_RES 120                       /* the FM-1's internal picture, PF_RES x PF_RES, shown doubled */
#define PF_NWAVE 32                      /* the input's waveform, for the AUDIO shape */

/* the patch: X(id, kind, lo, hi, default, name). Kinds: F a number, I a whole number, E a choice (lo..hi) */
#define PF_PARAMS(X) \
    X(xs, E, 0, 4, 0, "SHAPE") X(xr, I, 1, 9, 3, "RATIO") X(xd, F, -1, 1, 0.1f, "DRIFT") X(xf, F, 0, 1, 0, "FM") \
    X(xa, F, 0, 1, 0.8f, "LEVEL") \
    X(ys, E, 0, 4, 0, "SHAPE") X(yr, I, 1, 9, 2, "RATIO") X(yd, F, -1, 1, 0, "DRIFT") X(yf, F, 0, 1, 0, "FM") \
    X(ya, F, 0, 1, 0.7f, "LEVEL") \
    X(zs, E, 0, 4, 3, "SHAPE") X(zr, I, 1, 96, 24, "RATIO") X(zd, F, -1, 1, 0.2f, "DRIFT") X(zw, F, 0, 1, 0.5f, "DUTY") \
    X(zg, F, 0, 1, 0, "GATE") \
    X(ms, E, 0, 4, 0, "SHAPE") X(mr, I, 1, 9, 1, "RATIO") X(md, F, -1, 1, 0.15f, "DRIFT") X(ma, F, 0, 1, 0.4f, "DEPTH") \
    X(scan, E, 0, 3, 0, "SCAN") X(lines, I, 4, 72, 30, "LINES") \
    X(disp, F, 0, 1, 0, "BEND") X(zmod, F, 0, 1, 0, "LIGHT") X(fg, E, 0, 3, 1, "GEOMETRY") X(ff, F, 0, 1, 0.4f, "FREQ") \
    X(fs, F, -1, 1, 0.3f, "SPEED") X(fw, F, 0, 1, 0.2f, "WARP") \
    X(sym, I, 1, 8, 1, "SYMMETRY") X(mir, E, 0, 1, 0, "MIRROR") X(echo, I, 0, 4, 0, "ECHOES") \
    X(edel, F, 0, 1, 0.3f, "ECHO TIME") \
    X(tilt, F, -1, 1, 0, "TILT") X(rx, F, -1, 1, 0.15f, "TURN X") X(ry, F, -1, 1, 0.2f, "TURN Y") \
    X(persp, F, 0, 1, 0.5f, "DEPTH") X(size, F, 0.2f, 1.3f, 0.85f, "SIZE") \
    X(fbm, F, 0, 1, 0, "AMOUNT") X(fbz, F, -1, 1, 0.3f, "ZOOM") X(fbr, F, -1, 1, 0.1f, "TURN") \
    X(fbx, F, -1, 1, 0, "SHIFT X") X(fby, F, -1, 1, 0, "SHIFT Y") \
    X(tube, E, 0, 3, 1, "PHOSPHOR") X(persist, F, 0, 1, 0.5f, "PERSIST") X(focus, F, 0, 1, 0.3f, "FOCUS") \
    X(gain, F, 0, 1, 0.55f, "GAIN") X(yoke, F, 0, 1, 0.4f, "YOKE") X(sag, F, 0, 1, 0.4f, "SAG") \
    X(burn, F, 0, 1, 0.2f, "BURN") X(glass, F, 0, 1, 0.5f, "GLASS") X(speed, F, 0, 1, 0.5f, "SPEED") \
    X(react, F, 0, 1, 0.5f, "REACT")

#define PF_ENUM_P(id, k, lo, hi, def, name) P_##id,
enum { PF_PARAMS(PF_ENUM_P) PF_NP };
#undef PF_ENUM_P
enum { PK_F, PK_I, PK_E };
typedef struct { const char *id, *name; uint8_t kind; float lo, hi, def; } pf_param_t;
extern const pf_param_t pf_param[PF_NP];

enum { SH_SIN, SH_TRI, SH_SAW, SH_SQR, SH_AUDIO, PF_NSHAPE };
enum { SC_VECTOR, SC_RASTER, SC_POLAR, SC_GRID, PF_NSCAN };
enum { GE_LINES, GE_RINGS, GE_SPOKES, GE_CHECKER, PF_NGEOM };
enum { TU_P31, TU_P7, TU_P4, TU_P22, PF_NTUBE };

typedef struct pf_vs {
    float p[PF_NP];                      /* the patch */
    float tt_hi, tt_lo;                  /* the scene's time, seconds: tt_hi * 16 + tt_lo (moves at SPEED) */
    float lv, hi, kick;                  /* the input's level, highs (0..2, normalised) and kick (1 at a kick, falling) */
    float dg;                            /* the degauss coil, 0..1.6 (dying away) */
    float wave[PF_NWAVE];                /* the input's waveform, -1..1 (the AUDIO shape) */
    uint8_t inv, clr, blk;               /* invert, clear the phosphor this frame, blackout */
} pf_vs_t;

/* ------------------------------------------------------------------ the parameter stream (HD viewer) */
/*   viewer -> FM-1   F0 7D 'F' 'S' 30 F7   hello (about once a second): send the state
 *   FM-1 -> viewer   F0 7D 'F' 'S' 32 ver f_lo f_hi {v_lo v_hi} x PF_NFIELD F7
 *     ver = PF_PACK_VERSION; f = the logical frame number (14 bit, wraps); each field 14 bit (7 + 7), in the order
 *     the patch (PF_PARAMS), tt_hi, tt_lo, lv, hi, kick, dg, wave[0..31], inv, clr, blk: a number as
 *     (v - lo) / (hi - lo) * 16383, a whole number or a choice as itself. */
#define PF_PACK_VERSION 2
enum { PF_F_FLOAT, PF_F_BYTE };
typedef struct { const char *name; uint16_t off; uint8_t kind; float lo, hi; } pf_field_t;
int pf_fields(const pf_field_t **f);                       /* returns the count */
#define PF_PACK_MAX 256u
uint32_t pf_pack(uint8_t *m, const pf_vs_t *s, uint32_t frame);   /* returns the length */
int pf_unpack(pf_vs_t *s, uint32_t *frame, const uint8_t *m, uint32_t n);   /* the host test; 1 = ok */

/* ------------------------------------------------------------------ rendering on the FM-1 */
void pf_synth_reset(void);                                 /* a dark tube */
void pf_synth_frame(const pf_vs_t *s, int n);              /* begin + work(all) + show */
/* the next internal picture from s, covering n logical frames (the phosphor fades n frames' worth), in pieces:
 * the main loop stays free while a picture is computed. The shown picture is untouched until pf_synth_show. */
void pf_synth_begin(const pf_vs_t *s, int n);
int pf_synth_work(int rows);                               /* 1: done */
void pf_synth_show(void);
/* n rows from y0 of the 240 x 240 screen (the internal picture doubled, scanlines), RGB565 */
void pf_synth_rows(uint16_t *out, int y0, int n, int w);
/* the engine's buffers as scratch while it does not run (the intro): at least need bytes, or 0 */
void *pf_synth_scratch(uint32_t need);

#endif
