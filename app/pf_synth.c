/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the video synthesizer on the FM-1 (see pf_synth.h for the signal path). The picture is
 * PF_RES x PF_RES, 8 bits a colour, in two buffers: the last picture (the feedback source) and the next. The
 * HD viewer's GLSL (fm1-mirror/phosphor.html) is this file in WebGL; keep them in step. */
#include <stddef.h>
#include "pf_synth.h"
#include "pl_math.h"
#include "pl_port.h"

#define R PF_RES
static uint8_t pic[2][R * R * 3] PL_POOL;
static int cur;                          /* pic[cur]: the newest picture */
static float scan_now;                   /* the newest picture's display settings */
static uint8_t inv_now;

/* ------------------------------------------------------------------ small maths (no libm on the FM-1) */
static inline float frac(float x) { return x - pl_floorf(x); }
static inline float cos01(float x) { return pl_fsin01(frac(x + 0.25f)); }   /* cos(2 pi x) */
static inline float sin01(float x) { return pl_fsin01(frac(x)); }           /* sin(2 pi x) */

static inline float pf_sqrtf(float x)
{
    union { float f; uint32_t i; } u;
    float y;
    if (!(x > 1e-12f)) return 0.0f;
    u.f = x;
    u.i = 0x5F3759DFu - (u.i >> 1);
    y = u.f;
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    return x * y;
}

/* atan2(y, x) in turns, 0..1 (0 = +x, counter-clockwise), ~1e-5 */
static inline float atan01(float y, float x)
{
    float ax = pl_absf(x), ay = pl_absf(y), z, z2, a;
    if (ax < 1e-12f && ay < 1e-12f) return 0.0f;
    z = ax > ay ? ay / ax : ax / ay;
    z2 = z * z;
    a = z * (0.99997726f + z2 * (-0.33262347f + z2 * (0.19354346f + z2 * (-0.11643287f + z2 * (0.05265332f +
        z2 * -0.01172120f)))));
    if (ay > ax) a = 1.57079633f - a;
    if (x < 0.0f) a = 3.14159265f - a;
    if (y < 0.0f) a = -a;
    a *= 0.15915494f;
    return a < 0.0f ? a + 1.0f : a;
}

static inline float smooth(float e0, float e1, float x)
{
    float t = pl_clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* ------------------------------------------------------------------ the oscillators */
typedef struct {
    int shape, geom, k;                  /* k: whole spokes */
    float freq, ph, mod, lvl, ca, sa, w, iw0, iw1;
} osc_t;

/* one wave value 0..1 at x (turns), with the skew / pulse width */
static inline float wave(const osc_t *o, float x)
{
    float f = frac(x), g = f < o->w ? f * o->iw0 : 0.5f + (f - o->w) * o->iw1;
    switch (o->shape) {
    case SH_SINE: return 0.5f - 0.5f * cos01(g);
    case SH_TRI: return 1.0f - pl_absf(2.0f * g - 1.0f);
    case SH_SAW: return g;
    default: return g < 0.5f ? 1.0f : 0.0f;
    }
}

/* the oscillator at p, its phase pushed by m (-1..1) */
static inline float osc(const osc_t *o, float px, float py, float r, float a, float m)
{
    float off = o->ph + o->mod * 2.0f * m;
    switch (o->geom) {
    case GE_LINES: return wave(o, (px * o->ca + py * o->sa) * 0.5f * o->freq + off);
    case GE_RINGS: return wave(o, r * 0.5f * o->freq + off);
    case GE_SPOKES: return wave(o, (a + o->ph) * (float)o->k + o->mod * 2.0f * m);
    default: {
        float u1 = (px * o->ca + py * o->sa) * 0.5f * o->freq, u2 = (py * o->ca - px * o->sa) * 0.5f * o->freq;
        return pl_absf(wave(o, u1 + off) - wave(o, u2 + off));
    }
    }
}

static void osc_setup(osc_t *o, const pf_vs_t *s, int i)
{
    float w = pl_clampf(s->width[i], 0.02f, 0.98f);
    o->shape = s->shape[i];
    o->geom = s->geom[i];
    o->freq = s->freq[i];
    o->k = (int)(s->freq[i] + 0.5f);
    if (o->k < 1) o->k = 1;
    o->ph = s->phase[i];
    o->mod = s->mod[i];
    o->lvl = s->level[i];
    o->ca = cos01(s->angle[i]);
    o->sa = sin01(s->angle[i]);
    o->w = w;
    o->iw0 = 0.5f / w;
    o->iw1 = 0.5f / (1.0f - w);
}

/* ------------------------------------------------------------------ the picture */
void pf_synth_reset(void)
{
    pl_memset(pic, 0, sizeof pic);
}

static inline uint8_t u8(float v)        /* truncated: the feedback always falls back to black */
{
    v = pl_clampf(v, 0.0f, 1.0f) * 255.0f;
    return (uint8_t)(int32_t)v;
}

/* the picture in work: its state and what follows from it once (pf_synth_begin), the next row to compute */
static struct {
    pf_vs_t s;
    osc_t o[PF_NOSC];
    float zoom, rc, rs, sx, sy, keep, m[9];
    int need_r, need_a, y;
} job;

void pf_synth_begin(const pf_vs_t *src, int n)
{
    const pf_vs_t *s = &job.s;
    osc_t *o = job.o;
    float *m = job.m, decay, hc, hs, k3, sq;
    int i;
    job.s = *src;
    job.y = 0;
    if (n < 1) n = 1;
    if (n > 16) n = 16;
    for (i = 0; i < PF_NOSC; i++) osc_setup(&o[i], s, i);
    job.need_r = job.need_a = s->sym == SY_KALEIDO;
    for (i = 0; i < PF_NOSC; i++) {
        if (o[i].geom == GE_RINGS) job.need_r = 1;
        if (o[i].geom == GE_SPOKES) job.need_a = 1;
    }
    /* the feedback over n frames: zoom^n, rotation and shift n times, the hue turned n times */
    job.zoom = pl_powf(pl_clampf(s->fb_zoom, 0.5f, 2.0f), (float)n);
    job.rc = cos01(-s->fb_rot * (float)n);
    job.rs = sin01(-s->fb_rot * (float)n);
    job.sx = s->fb_dx * (float)n;
    job.sy = s->fb_dy * (float)n;
    decay = s->fbmode == FB_MIX ? 1.0f : pl_powf(pl_clampf(s->fb_amt, 0.0f, 1.0f), (float)n);
    hc = cos01(s->fb_hue * (float)n);
    hs = sin01(s->fb_hue * (float)n);
    k3 = (1.0f - hc) / 3.0f;
    sq = 0.57735027f * hs;
    m[0] = hc + k3; m[1] = k3 - sq; m[2] = k3 + sq;
    m[3] = k3 + sq; m[4] = hc + k3; m[5] = k3 - sq;
    m[6] = k3 - sq; m[7] = k3 + sq; m[8] = hc + k3;
    for (i = 0; i < 9; i++) m[i] *= decay;
    /* MIX: how much of the old picture stays over n frames, where the key lets the new one in fully */
    job.keep = pl_powf(pl_clampf(s->fb_amt, 0.0f, 1.0f), (float)n);
}

/* up to rows more rows of the picture in work (into the buffer not shown); 1 when it is all there */
int pf_synth_work(int rows)
{
    const pf_vs_t *s = &job.s;
    const osc_t *o = job.o;
    const float *m = job.m, zoom = job.zoom, rc = job.rc, rs = job.rs, sx = job.sx, sy = job.sy, keep = job.keep;
    const int need_r = job.need_r, need_a = job.need_a;
    const uint8_t *old = pic[cur];
    uint8_t *nw = pic[cur ^ 1];
    int i, x, y, y_end = job.y + rows;
    if (y_end > R) y_end = R;
    for (y = job.y; y < y_end; y++) {
        float py0 = 1.0f - ((float)y + 0.5f) * (2.0f / (float)R);
        for (x = 0; x < R; x++) {
            float px0 = ((float)x + 0.5f) * (2.0f / (float)R) - 1.0f, px = px0, py = py0, r = 0.0f, a = 0.0f;
            float vC, vB, vA, luma, col[3], fb[3], alpha;
            const uint8_t *op = &old[(y * R + x) * 3];
            uint8_t *np = &nw[(y * R + x) * 3];
            /* space: symmetry, scale, warp */
            if (s->sym == SY_MIRROR_X || s->sym == SY_MIRROR_XY) px = pl_absf(px);
            if (s->sym == SY_MIRROR_XY) py = pl_absf(py);
            if (s->sym == SY_KALEIDO) {
                float rr = pf_sqrtf(px * px + py * py), aa = atan01(py, px) * 6.0f;
                aa = pl_absf(frac(aa) - 0.5f) * (1.0f / 6.0f);
                px = rr * cos01(aa);
                py = rr * sin01(aa);
            }
            px *= s->scale;
            py *= s->scale;
            if (s->warp > 0.0f) {
                float wx = sin01(py * 0.75f + s->warp_ph), wy = sin01(px * 0.75f + s->warp_ph + 0.25f);
                px += s->warp * 0.3f * wx;
                py += s->warp * 0.3f * wy;
            }
            if (need_r) r = pf_sqrtf(px * px + py * py);
            if (need_a) a = atan01(py, px);
            /* the oscillators: C hears the last picture's brightness here, B hears C, A hears B */
            luma = ((float)op[0] * 0.299f + (float)op[1] * 0.587f + (float)op[2] * 0.114f) * (1.0f / 255.0f);
            vC = osc(&o[2], px, py, r, a, luma * 2.0f - 1.0f);
            vB = osc(&o[1], px, py, r, a, vC * 2.0f - 1.0f);
            vA = osc(&o[0], px, py, r, a, vB * 2.0f - 1.0f);
            vA *= o[0].lvl;
            vB *= o[1].lvl;
            vC *= o[2].lvl;
            /* the mixer */
            switch (s->mix) {
            case MX_ADD: luma = vA + vB + vC; break;
            case MX_MULT:
                luma = (1.0f - o[0].lvl + vA) * (1.0f - o[1].lvl + vB) * (1.0f - o[2].lvl + vC);
                break;
            case MX_DIFF: luma = pl_absf(pl_absf(vA - vB) - vC); break;
            default: luma = pl_maxf(vA, pl_maxf(vB, vC)); break;
            }
            luma = pl_clampf((luma - 0.5f) * s->contrast + 0.5f, 0.0f, 1.0f);
            if (s->poster >= 2u) {
                float q = (float)s->poster, l = pl_floorf(luma * q);
                if (l > q - 1.0f) l = q - 1.0f;
                luma = l / (q - 1.0f);
            }
            /* the colorizer: a cosine palette over the brightness */
            {
                float t = luma * s->spread + s->hue, b = s->bright * luma, k = 1.0f - s->sat, sat2 = 2.0f * s->sat;
                col[0] = b * (k + sat2 * (0.5f + 0.5f * cos01(t)));
                col[1] = b * (k + sat2 * (0.5f + 0.5f * cos01(t + 0.33333333f)));
                col[2] = b * (k + sat2 * (0.5f + 0.5f * cos01(t + 0.66666667f)));
            }
            /* the feedback: where the last picture's pixel landing here came from */
            if (s->clear) fb[0] = fb[1] = fb[2] = 0.0f;
            else {
                float qx = (px0 - sx) * rc - (py0 - sy) * rs, qy = (px0 - sx) * rs + (py0 - sy) * rc;
                int ix, iy;
                qx /= zoom;
                qy /= zoom;
                ix = (int)pl_floorf((qx + 1.0f) * 0.5f * (float)R);
                iy = (int)pl_floorf((1.0f - qy) * 0.5f * (float)R);
                if (ix < 0 || iy < 0 || ix >= R || iy >= R) fb[0] = fb[1] = fb[2] = 0.0f;
                else {
                    const uint8_t *f = &old[(iy * R + ix) * 3];
                    float fr = (float)f[0] * (1.0f / 255.0f), fg = (float)f[1] * (1.0f / 255.0f),
                          fbb = (float)f[2] * (1.0f / 255.0f);
                    fb[0] = m[0] * fr + m[1] * fg + m[2] * fbb;
                    fb[1] = m[3] * fr + m[4] * fg + m[5] * fbb;
                    fb[2] = m[6] * fr + m[7] * fg + m[8] * fbb;
                }
            }
            alpha = s->fb_key <= 0.001f ? 1.0f : smooth(s->fb_key - 0.04f, s->fb_key + 0.04f, luma);
            for (i = 0; i < 3; i++) {
                float c = col[i] * alpha, v;
                switch (s->fbmode) {
                case FB_MAX: v = pl_maxf(c, fb[i]); break;
                case FB_ADD: v = c + fb[i]; break;
                default: {
                    float stay = 1.0f - alpha * (1.0f - keep);
                    v = fb[i] * stay + col[i] * (1.0f - stay);
                } break;
                }
                np[i] = u8(v);
            }
        }
    }
    job.y = y_end;
    return job.y >= R;
}

/* the computed picture becomes the one shown (and the next one's feedback source) */
void pf_synth_show(void)
{
    cur ^= 1;
    scan_now = job.s.scan;
    inv_now = job.s.invert;
}

void pf_synth_frame(const pf_vs_t *s, int n)
{
    pf_synth_begin(s, n);
    (void)pf_synth_work(R);
    pf_synth_show();
}

void pf_synth_rows(uint16_t *out, int y0, int n, int w)
{
    int y, x;
    const uint8_t *p = pic[cur];
    int dim_odd = (int)(255.0f * (1.0f - 0.65f * pl_clampf(scan_now, 0.0f, 1.0f)));
    for (y = y0; y < y0 + n; y++) {
        const uint8_t *row = &p[(y >> 1) * R * 3];
        uint16_t *o = out + (y - y0) * w;
        int dim = (y & 1) ? dim_odd : 256;   /* scanlines: every other screen row darker */
        for (x = 0; x < w; x++) {
            const uint8_t *c = &row[(x >> 1) * 3];
            int r = c[0] * dim >> 8, g = c[1] * dim >> 8, b = c[2] * dim >> 8;
            if (inv_now) { r = 255 - r; g = 255 - g; b = 255 - b; }
            o[x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    }
}

/* ------------------------------------------------------------------ the parameter stream */
#define FL(name, lo, hi) {(uint16_t)offsetof(pf_vs_t, name), PF_F_FLOAT, lo, hi}
#define BY(name) {(uint16_t)offsetof(pf_vs_t, name), PF_F_BYTE, 0.0f, 0.0f}
static const pf_field_t FIELDS[] = {
    BY(shape[0]), BY(shape[1]), BY(shape[2]), BY(geom[0]), BY(geom[1]), BY(geom[2]),
    FL(freq[0], 0.0f, 48.0f), FL(freq[1], 0.0f, 48.0f), FL(freq[2], 0.0f, 48.0f),
    FL(angle[0], 0.0f, 1.0f), FL(angle[1], 0.0f, 1.0f), FL(angle[2], 0.0f, 1.0f),
    FL(phase[0], 0.0f, 1.0f), FL(phase[1], 0.0f, 1.0f), FL(phase[2], 0.0f, 1.0f),
    FL(mod[0], 0.0f, 1.0f), FL(mod[1], 0.0f, 1.0f), FL(mod[2], 0.0f, 1.0f),
    FL(level[0], 0.0f, 1.0f), FL(level[1], 0.0f, 1.0f), FL(level[2], 0.0f, 1.0f),
    FL(width[0], 0.0f, 1.0f), FL(width[1], 0.0f, 1.0f), FL(width[2], 0.0f, 1.0f),
    BY(mix), BY(poster), FL(contrast, 0.0f, 4.0f), FL(hue, 0.0f, 1.0f), FL(spread, 0.0f, 3.0f),
    FL(sat, 0.0f, 1.0f), FL(bright, 0.0f, 2.0f),
    BY(fbmode), FL(fb_amt, 0.0f, 1.0f), FL(fb_zoom, 0.9f, 1.1f), FL(fb_rot, -0.01f, 0.01f),
    FL(fb_dx, -0.02f, 0.02f), FL(fb_dy, -0.02f, 0.02f), FL(fb_hue, -0.03f, 0.03f), FL(fb_key, 0.0f, 1.0f),
    BY(sym), FL(scale, 0.0f, 4.0f), FL(warp, 0.0f, 1.0f), FL(warp_ph, 0.0f, 1.0f), FL(scan, 0.0f, 1.0f),
    BY(invert), BY(clear),
};
#define NFIELD ((int)(sizeof FIELDS / sizeof FIELDS[0]))

int pf_fields(const pf_field_t **f)
{
    *f = FIELDS;
    return NFIELD;
}

uint32_t pf_pack(uint8_t *m, const pf_vs_t *s, uint32_t frame)
{
    uint32_t n = 0;
    int i;
    const uint8_t *base = (const uint8_t *)s;
    m[n++] = 0xF0u; m[n++] = 0x7Du; m[n++] = 'F'; m[n++] = 'S'; m[n++] = 0x32u;
    m[n++] = PF_PACK_VERSION;
    m[n++] = (uint8_t)(frame & 127u);
    m[n++] = (uint8_t)((frame >> 7) & 127u);
    for (i = 0; i < NFIELD; i++) {
        const pf_field_t *f = &FIELDS[i];
        uint32_t v;
        if (f->kind == PF_F_BYTE) v = base[f->off];
        else {
            float x;
            pl_memcpy(&x, base + f->off, sizeof x);
            x = pl_clampf((x - f->lo) / (f->hi - f->lo), 0.0f, 1.0f);
            v = (uint32_t)(int32_t)(x * 16383.0f + 0.5f);
        }
        if (v > 16383u) v = 16383u;
        m[n++] = (uint8_t)(v & 127u);
        m[n++] = (uint8_t)(v >> 7);
    }
    m[n++] = 0xF7u;
    return n;
}

int pf_unpack(pf_vs_t *s, uint32_t *frame, const uint8_t *m, uint32_t n)
{
    uint8_t *base = (uint8_t *)s;
    uint32_t k = 8;
    int i;
    if (n != 9u + 2u * (uint32_t)NFIELD || m[0] != 0xF0u || m[4] != 0x32u || m[5] != PF_PACK_VERSION) return 0;
    *frame = (uint32_t)m[6] | (uint32_t)m[7] << 7;
    for (i = 0; i < NFIELD; i++, k += 2) {
        const pf_field_t *f = &FIELDS[i];
        uint32_t v = (uint32_t)m[k] | (uint32_t)m[k + 1] << 7;
        if (f->kind == PF_F_BYTE) base[f->off] = (uint8_t)v;
        else {
            float x = f->lo + (f->hi - f->lo) * (float)(int32_t)v / 16383.0f;
            pl_memcpy(base + f->off, &x, sizeof x);
        }
    }
    return 1;
}
