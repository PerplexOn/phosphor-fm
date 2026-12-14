/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the beam engine on the FM-1 (see pf_synth.h). The path and the yoke follow docs/beam.html's JS
 * line by line; the phosphor is three 120 x 120 buffers (flash, afterglow, burn-in; Q12, 4096 = 1.0), the glow a
 * quarter of them blurred, the picture RGB565 in two buffers (the one shown, the next). A picture is made in steps
 * (pf_synth_work): the phosphor fades (and is fed back), the beam writes, the glow, the tube. */
#include <stddef.h>
#include "pf_synth.h"
#include "pl_math.h"
#include "pl_port.h"

#define R PF_RES
#define G2 (R / 2)                       /* the glow's size */
#define TAU 6.28318531f
#define NPATH 3750                       /* path points a picture (the viewer: 15000; each point here is 4 beam steps) */
#define SUB 4
#define Q 4096.0f

/* ------------------------------------------------------------------ the patch's table */
#define PF_ROW(id, k, lo, hi, def, name) {#id, name, PK_##k, (float)(lo), (float)(hi), (float)(def)},
const pf_param_t pf_param[PF_NP] = { PF_PARAMS(PF_ROW) };
#undef PF_ROW

/* ------------------------------------------------------------------ memory */
static struct {                          /* (also the intro's scratch: pf_synth_scratch) */
    uint16_t fast[R * R], slow[2][R * R], burn[R * R];
    float tgt[NPATH * 3];
} M PL_POOL;
static uint16_t glow[G2 * G2] PL_POOL, gtmp[G2 * G2] PL_POOL;
static uint16_t pic[2][R * R] PL_POOL;
static int cur, sl;                      /* pic[cur]: shown; M.slow[sl]: the afterglow now */
static uint8_t inv_now, blk_now;

void *pf_synth_scratch(uint32_t need) { return need <= sizeof M ? (void *)&M : (void *)0; }

/* ------------------------------------------------------------------ small maths */
static inline float frac(float x) { return x - pl_floorf(x); }
static inline float sinr(float a) { return pl_fsin01(frac(a * 0.15915494f)); }   /* sin of radians */
static inline float cosr(float a) { return pl_fsin01(frac(a * 0.15915494f + 0.25f)); }
static inline float sqrtf_(float x)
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
static inline float atan2r(float y, float x)   /* radians, -pi..pi */
{
    float ax = pl_absf(x), ay = pl_absf(y), z, z2, a;
    if (ax < 1e-12f && ay < 1e-12f) return 0.0f;
    z = ax > ay ? ay / ax : ax / ay;
    z2 = z * z;
    a = z * (0.99997726f + z2 * (-0.33262347f + z2 * (0.19354346f + z2 * (-0.11643287f + z2 * (0.05265332f +
        z2 * -0.01172120f)))));
    if (ay > ax) a = 1.57079633f - a;
    if (x < 0.0f) a = 3.14159265f - a;
    return y < 0.0f ? -a : a;
}
static inline float smooth(float a, float b, float x)
{
    float t = pl_clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
static inline float roundf_(float x) { return pl_floorf(x + 0.5f); }

/* ------------------------------------------------------------------ the frame's state */
static pf_vs_t S;
#define P(id) S.p[P_##id]
static float tt, kickR, levR;            /* the time; the kick and level times REACT */

/* the oscillators: a shape at phase a (radians); AUDIO reads the input's waveform */
static float osc(int s, float a, int off)
{
    float f = frac(a * 0.15915494f);
    switch (s) {
    case SH_SIN: return pl_fsin01(f);
    case SH_TRI: return f < 0.5f ? 4.0f * f - 1.0f : 3.0f - 4.0f * f;
    case SH_SAW: return 2.0f * f - 1.0f;
    case SH_SQR: return f < 0.5f ? 1.0f : -1.0f;
    default: {
        float x = f * (float)PF_NWAVE + (float)off;
        int i = (int)x;
        float t = x - (float)i;
        return S.wave[i % PF_NWAVE] * (1.0f - t) + S.wave[(i + 1) % PF_NWAVE] * t;
    }
    }
}

/* the field: bends and lights the beam's lines, 0..1 */
static float field(float x, float y, float t)
{
    float fr = 2.0f + P(ff) * 14.0f, w = P(fw), v;
    float wx = x + w * 0.35f * sinr(y * 3.1f + t * 0.7f), wy = y + w * 0.35f * sinr(x * 2.7f - t * 0.6f);
    switch ((int)P(fg)) {
    case GE_LINES: v = sinr(fr * (wx * 0.8f + wy * 0.6f) + t * 2.2f); break;
    case GE_RINGS: v = sinr(fr * sqrtf_(wx * wx + wy * wy) - t * 2.5f); break;
    case GE_SPOKES: v = sinr(roundf_(fr * 0.5f) * atan2r(wy, wx) + t * 1.6f + sqrtf_(wx * wx + wy * wy) * 2.0f); break;
    default: v = sinr(fr * 0.7f * wx + t) * sinr(fr * 0.7f * wy - t * 0.8f); break;
    }
    return 0.5f + 0.5f * v;
}

/* ------------------------------------------------------------------ the path */
static int npath;
static uint16_t exc[40 * 40] PL_POOL;
static float exK = 1.0f;

typedef struct { float ca, sa, cb, sb, per, sz, rc, rs; int mirror; float bright; } copy_t;

static void put(const copy_t *c, float x, float y, float z, float depth)
{
    /* rot3: about x (a), then y (b); perspective; size; the copy's turn and mirror */
    float y1 = c->ca * y - c->sa * depth, z1 = c->sa * y + c->ca * depth;
    float X = c->cb * x + c->sb * z1, Y = y1, Z = -c->sb * x + c->cb * z1, k = 1.0f / (1.0f + c->per * 0.55f * Z);
    float *t;
    if (npath >= NPATH) return;
    X *= k * c->sz;
    Y *= k * c->sz;
    if (c->mirror) X = -X;
    t = &M.tgt[npath * 3];
    t[0] = c->rc * X - c->rs * Y;
    t[1] = c->rs * X + c->rc * Y;
    t[2] = pl_maxf(0.0f, z) * c->bright * (0.6f + 0.4f * k);
    npath++;
}
static void blank(void)
{
    if (npath > 0 && npath < NPATH) {
        float *t = &M.tgt[npath * 3];
        t[0] = t[-3];
        t[1] = t[-2];
        t[2] = 0.0f;
        npath++;
    }
}

static float gate(float u, float phZ)
{
    if (P(zg) <= 0.0f) return 1.0f;
    return 1.0f - P(zg) * (1.0f - smooth(P(zw) - 0.06f, P(zw) + 0.06f, 0.5f + 0.5f * osc((int)P(zs), TAU * roundf_(P(zr)) * u + phZ, 7)));
}

/* one copy of the path at time t2, made a few points at a time (trace_begin, then trace_step until it says done):
 * the same points in the same order as all at once, so the main loop never waits long for it */
static struct {
    copy_t c;
    float dispK, phX, phY, phZ, phM, ft, xr, yr, mr;
    int xs, ys, ms, scan, cnt, L, passes, per1, k, n;
} T;

static void trace_begin(int cnt, float t2, float bright, float ang, int mirror)
{
    copy_t *c = &T.c;
    float a3 = P(tilt) * 1.1f + TAU * P(rx) * t2 * 0.05f, b3 = TAU * P(ry) * t2 * 0.05f;
    T.dispK = P(disp) * (1.0f + levR * 1.2f + kickR * 0.8f);
    T.phX = TAU * P(xd) * t2 * 0.25f; T.phY = TAU * P(yd) * t2 * 0.25f; T.phZ = TAU * P(zd) * t2 * 0.5f;
    T.phM = TAU * P(md) * t2 * 0.25f; T.ft = t2 * P(fs) * 1.5f;
    T.xr = roundf_(P(xr)); T.yr = roundf_(P(yr)); T.mr = roundf_(P(mr));
    T.xs = (int)P(xs); T.ys = (int)P(ys); T.ms = (int)P(ms);
    c->ca = cosr(a3); c->sa = sinr(a3); c->cb = cosr(b3); c->sb = sinr(b3);
    c->per = P(persp);
    c->sz = P(size) * (1.0f + kickR * 0.12f);
    c->rc = cosr(ang); c->rs = sinr(ang);
    c->mirror = mirror;
    c->bright = bright;
    T.scan = (int)P(scan);
    T.cnt = cnt;
    T.k = 0;
    switch (T.scan) {
    case SC_VECTOR: T.n = cnt + 1; break;
    case SC_RASTER:
    case SC_GRID:
        T.L = (int)roundf_(P(lines));
        T.passes = T.scan == SC_GRID ? 2 : 1;
        T.per1 = cnt / (T.L * T.passes);
        if (T.per1 < 8) T.per1 = 8;
        T.n = T.passes * T.L * T.per1;
        break;
    default:
        T.L = (int)roundf_(P(lines) * 0.5f);
        if (T.L < 2) T.L = 2;
        T.n = cnt + 1;
        break;
    }
}

static int trace_step(int budget)        /* 1: this copy is done */
{
    const copy_t *c = &T.c;
    const float dispK = T.dispK, phX = T.phX, phY = T.phY, phZ = T.phZ, phM = T.phM, ft = T.ft;
    const float xr = T.xr, yr = T.yr, mr = T.mr;
    const int xs = T.xs, ys = T.ys, ms = T.ms, cnt = T.cnt;
    int end = pl_mini(T.n, T.k + budget), k;
    switch (T.scan) {
    case SC_VECTOR:
        for (k = T.k; k < end; k++) {
            int i = k;
            float u = (float)i / (float)cnt, m = osc(ms, TAU * mr * u + phM, 3);
            float x = P(xa) * osc(xs, TAU * xr * u + phX + P(xf) * 4.0f * m, 0);
            float y = P(ya) * osc(ys, TAU * yr * u + phY + P(yf) * 4.0f * m, 5);
            float z = gate(u, phZ);
            if (P(disp) > 0.0f || P(zmod) > 0.0f) {
                float f = field(x, y, ft), rr = 1.0f + dispK * 0.5f * (f - 0.5f);
                x *= rr;
                y *= rr;
                z *= 1.0f - P(zmod) + P(zmod) * f;
            }
            put(c, x, y, z, P(ma) * m * 0.7f);
        }
        break;
    case SC_RASTER:
    case SC_GRID: {
        const int L = T.L, per1 = T.per1;
        for (k = T.k; k < end; k++) {
            int i = k % per1, j = (k / per1) % L, pass = k / (per1 * L);
            float yl = 1.0f - 2.0f * ((float)j + 0.5f) / (float)L;
            float shift = P(xa) * 0.15f * osc(xs, TAU * xr * (float)j / (float)L + phX, 0);
            float u = (float)i / (float)(per1 - 1), xl = 2.0f * u - 1.0f + shift;
            float px = pass ? yl : xl, py = pass ? xl : yl, f = field(px, py, ft);
            float m = osc(ms, TAU * mr * u + phM, 3);
            float wave = P(ya) * 0.25f * osc(ys, TAU * yr * u + phY + P(yf) * 4.0f * m, 5);
            float lift = dispK * 0.35f * (f - 0.5f) + wave;
            float z = gate(u, phZ) * (1.0f - P(zmod) + P(zmod) * f);
            if (pass) put(c, px + lift, py, z, P(ma) * m * 0.5f);
            else put(c, px, py + lift, z, P(ma) * m * 0.5f + lift * P(tilt) * 1.5f);
            if (i == per1 - 1) blank();
        }
    } break;
    default: {                           /* POLAR: a spiral of rings */
        const int L = T.L;
        for (k = T.k; k < end; k++) {
            int i = k;
            float u = (float)i / (float)cnt, th = TAU * (float)L * u, m = osc(ms, TAU * mr * u + phM, 3);
            float r = (0.05f + u * 0.92f) * (1.0f + P(xa) * 0.25f * osc(xs, xr * th + phX + P(xf) * 4.0f * m, 0));
            float t3 = th + P(ya) * 0.6f * osc(ys, TAU * yr * u + phY, 5);
            float x = r * cosr(t3), y = r * sinr(t3), f = field(x, y, ft), rr = 1.0f + dispK * 0.25f * (f - 0.5f);
            put(c, x * rr, y * rr, gate(u, phZ) * (1.0f - P(zmod) + P(zmod) * f), P(ma) * m * 0.6f);
        }
    } break;
    }
    T.k = end;
    if (T.k < T.n) return 0;
    blank();
    return 1;
}

/* the copies, in order: echoes oldest first, then the symmetry turns, then the mirror */
static struct { int sym, mir, ech, cnt, e, s, m, live; } PC;

static void path_begin(void)
{
    PC.sym = pl_clampi((int)roundf_(P(sym)), 1, 8);
    PC.mir = P(mir) >= 0.5f ? 2 : 1;
    PC.ech = pl_clampi((int)roundf_(P(echo)), 0, 4);
    PC.cnt = NPATH / (PC.sym * PC.mir * (PC.ech + 1)) - 40;
    if (PC.cnt < 60) PC.cnt = 60;
    PC.e = PC.ech; PC.s = 0; PC.m = 0; PC.live = 0;
    npath = 0;
}

static int path_step(int budget)         /* 1: the whole path is there */
{
    while (budget > 0) {
        int before;
        if (!PC.live) {
            float b = 1.0f;
            int k;
            if (PC.e < 0) return 1;
            for (k = 0; k < PC.e; k++) b *= 0.6f;
            trace_begin(PC.cnt, tt - (float)PC.e * P(edel) * 0.6f, b, TAU * (float)PC.s / (float)PC.sym, PC.m == 1);
            PC.live = 1;
        }
        before = T.k;
        if (trace_step(budget)) {
            PC.live = 0;
            if (++PC.m >= PC.mir) { PC.m = 0; if (++PC.s >= PC.sym) { PC.s = 0; PC.e--; } }
        }
        budget -= T.k - before + 1;
    }
    return PC.e < 0 && !PC.live;
}

/* the exposure: where the path crowds, each point gives less light (the 90th percentile of a 40 x 40 grid) */
static void exposure(void)
{
    uint16_t hist[64];
    int i, nz = 0, want90, acc = 0;
    float want;
    pl_memset(exc, 0, sizeof exc);
    pl_memset(hist, 0, sizeof hist);
    for (i = 0; i < npath; i++) {
        const float *t = &M.tgt[i * 3];
        int gx = (int)((t[0] * 0.5f + 0.5f) * 40.0f), gy = (int)((t[1] * 0.5f + 0.5f) * 40.0f);
        if (t[2] <= 0.0f || gx < 0 || gy < 0 || gx >= 40 || gy >= 40) continue;
        exc[gy * 40 + gx]++;
    }
    for (i = 0; i < 1600; i++)
        if (exc[i]) { nz++; hist[exc[i] > 63 ? 63 : exc[i]]++; }
    if (!nz) return;
    want90 = nz * 9 / 10;
    for (i = 0; i < 64; i++) { acc += hist[i]; if (acc > want90) break; }
    want = pl_clampf(27.5f / (float)(i < 1 ? 1 : i), 0.12f, 1.0f);   /* (the viewer's 110, a quarter the points) */
    exK += (want - exK) * 0.15f;
}

/* ------------------------------------------------------------------ the yoke and the beam's light */
static struct { float x, y, vx, vy, load, ptx, pty, ptz; } beam;
static float dgT;                        /* the degauss swirl's own clock */

static inline void splat(float x, float y, uint32_t e)   /* bilinear, into flash and afterglow */
{
    /* the position in 1/256 pixel (floor, for anything from -4 px on): integer weights, no floor() */
    const int32_t FX = (int32_t)(((x * 0.5f + 0.5f) * (float)R - 0.5f) * 256.0f + 1024.0f) - 1024;
    const int32_t FY = (int32_t)(((0.5f - y * 0.5f) * (float)R - 0.5f) * 256.0f + 1024.0f) - 1024;
    const int ix = FX >> 8, iy = FY >> 8;
    const uint32_t wx = (uint32_t)FX & 255u, wy = (uint32_t)FY & 255u;
    uint32_t w[4];
    uint16_t *fa, *sw;
    int k;
    if (ix < -1 || iy < -1 || ix >= R || iy >= R) return;
    w[0] = (256u - wx) * (256u - wy); w[1] = wx * (256u - wy); w[2] = (256u - wx) * wy; w[3] = wx * wy;
    if (ix >= 0 && iy >= 0 && ix < R - 1 && iy < R - 1) {   /* all four inside: no checks */
        static const int OFF[4] = {0, 1, R, R + 1};
        fa = &M.fast[iy * R + ix];
        sw = &M.slow[sl][iy * R + ix];
        for (k = 0; k < 4; k++) {
            uint32_t a = (e * w[k]) >> 16, v;
            v = fa[OFF[k]] + a;
            fa[OFF[k]] = (uint16_t)(v > 65535u ? 65535u : v);
            v = sw[OFF[k]] + (a * 218u >> 8);         /* (x 0.85, as the viewer's g channel) */
            sw[OFF[k]] = (uint16_t)(v > 65535u ? 65535u : v);
        }
        return;
    }
    for (k = 0; k < 4; k++) {
        int px = ix + (k & 1), py = iy + (k >> 1), i;
        uint32_t a, v;
        if (px < 0 || py < 0 || px >= R || py >= R) continue;
        i = py * R + px;
        a = (e * w[k]) >> 16;
        v = M.fast[i] + a;
        M.fast[i] = (uint16_t)(v > 65535u ? 65535u : v);
        v = M.slow[sl][i] + (a * 218u >> 8);
        M.slow[sl][i] = (uint16_t)(v > 65535u ? 65535u : v);
    }
}

static int beam_i;

static void beam_points(int upto)
{
    const float w = 0.9f - 0.62f * P(yoke), zeta = 0.95f - 0.8f * P(yoke);
    /* each path point is SUB beam steps: the spring is stepped finer, so its ringing matches the viewer's */
    /* (the damping is held under (4 - w2) / 2 with a margin: above it the stepped spring blows up, at YOKE near 0) */
    const float w2 = w * w, c = pl_minf(2.0f * zeta * w, (3.6f - w2) * 0.5f);
    const float dg = S.dg;
    const float sagK = 1.0f - P(sag) * 0.18f * (beam.load + S.kick * P(react) * 0.9f);
    const float tauS = 0.06f * pl_exp2f(P(persist) * 5.392f);   /* 42^persist */
    const float eNorm = pl_minf(1.2f, pl_powf(0.3f / tauS, 0.65f)) * (1.0f - 0.55f * P(fbm));
    const float gain = (0.2f + P(gain) * 1.6f) * (1.0f - P(sag) * 0.25f * beam.load);
    const float wclip = 0.0035f + P(focus) * 0.016f;
    /* light per beam step: the viewer's Gaussian segment, its line density matched at R pixels */
    const float k_e = gain * 8.0f * exK * eNorm * 0.032f * wclip * (float)(R / 2) * Q * (blk_now ? 0.0f : 1.0f);
    static float load;
    if (beam_i == 0) load = 0.0f;
    for (; beam_i < upto && beam_i < npath; beam_i++) {
        const float *t = &M.tgt[beam_i * 3];
        int s;
        for (s = 1; s <= SUB; s++) {
            float f = (float)s / (float)SUB;
            float tx = beam.ptx + (t[0] - beam.ptx) * f, ty = beam.pty + (t[1] - beam.pty) * f, tz = t[2] > 0.0f ? t[2] : 0.003f;
            float x, y;
            beam.vx += (tx - beam.x) * w2 - beam.vx * c;
            beam.vy += (ty - beam.y) * w2 - beam.vy * c;
            beam.x += beam.vx;
            beam.y += beam.vy;
            if (!(beam.x > -4.0f && beam.x < 4.0f && beam.y > -4.0f && beam.y < 4.0f)) {   /* (also NaN) */
                beam.x = tx; beam.y = ty; beam.vx = 0.0f; beam.vy = 0.0f;
            }
            x = beam.x * sagK;
            y = beam.y * sagK;
            if (dg > 0.0f) {             /* degauss: a dying swirl and ripple */
                float r = sqrtf_(x * x + y * y), a = dg * dg * 0.35f * sinr(dgT * 0.03f + r * 9.0f);
                float ca = cosr(a), sa = sinr(a), x2 = x * ca - y * sa;
                y = x * sa + y * ca;
                x = x2 * (1.0f + dg * 0.06f * sinr(dgT * 0.05f + y * 14.0f));
            }
            {
                uint32_t e = (uint32_t)(tz * k_e);
                if (e) splat(x, y, e);   /* (no light: nothing to add) */
            }
            load += t[2] > 0.0f ? t[2] : 0.0f;
        }
        beam.ptx = t[0];
        beam.pty = t[1];
        beam.ptz = t[2];
    }
    if (beam_i >= npath) {
        beam.load += ((npath ? load / (float)(npath * SUB) : 0.0f) * 1.4f - beam.load) * 0.1f;
    }
}

/* ------------------------------------------------------------------ the phosphor fades, the feedback */
static float dt_ms;
static void fade_rows(int y0, int y1)
{
    const float tauS = 0.06f * pl_exp2f(P(persist) * 5.392f), f = dt_ms / 16.67f;
    const uint32_t kf = (uint32_t)(pl_expf(-dt_ms / 25.0f) * 65536.0f);
    const uint32_t ks = (uint32_t)(pl_expf(-dt_ms / (tauS * 1000.0f)) * pl_powf(1.0f - 0.035f * P(fbm), f) * 65536.0f);
    const float burnIn = P(burn) * P(burn) * 0.0009f * dt_ms / 16.0f;
    const uint32_t bi = (uint32_t)(burnIn * 65536.0f);
    const uint32_t bo = S.clr ? 0u : (uint32_t)(pl_expf(-dt_ms / (1000.0f * (20.0f + 400.0f * P(burn)))) * 65536.0f);
    const float fbm = P(fbm), zoom = pl_powf(1.0f + P(fbz) * 0.08f + P(react) * S.kick * 0.04f * (fbm > 0.0f ? 1.0f : 0.0f), f);
    const float a = P(fbr) * 0.03f * f, ca = cosr(a), sa = sinr(a), iz = 1.0f / zoom;
    const float shx = P(fbx) * 0.006f * f, shy = P(fby) * 0.006f * f;
    const uint16_t *old = M.slow[sl];
    uint16_t *nw = M.slow[sl ^ 1];
    const uint32_t mixk = (uint32_t)(fbm * 256.0f);
    int x, y;
    /* the feedback's source point, in 16.16 pixels: a straight line along each row, so one add a pixel */
    const int32_t dpx = (int32_t)(ca * iz * 65536.0f), dpy = (int32_t)(sa * iz * 65536.0f);
    const int32_t plo = -32768, phi = R * 65536 - 32768;
    for (y = y0; y < y1; y++) {
        float v = 1.0f - ((float)y + 0.5f) / (float)R, qy = v - 0.5f;   /* (uv: y up, as the viewer) */
        float qx0 = 0.5f / (float)R - 0.5f;
        float sx0 = (ca * qx0 + sa * qy) * iz + 0.5f - shx, sy0 = (-sa * qx0 + ca * qy) * iz + 0.5f - shy;
        int32_t PX = (int32_t)((sx0 * (float)R - 0.5f) * 65536.0f), PY = (int32_t)(((1.0f - sy0) * (float)R - 0.5f) * 65536.0f);
        for (x = 0; x < R; x++, PX += dpx, PY += dpy) {
            int i = y * R + x;
            uint32_t fa = M.fast[i], sw = old[i], b;
            if (S.clr) { M.fast[i] = 0; nw[i] = 0; M.burn[i] = 0; continue; }
            if (mixk) {                  /* the feedback: the afterglow seen again, zoomed, turned, shifted */
                uint32_t fb = 0;
                if (PX >= plo && PX <= phi && PY >= plo && PY <= phi) {
                    int ix = PX >> 16, iy = PY >> 16;
                    uint32_t wx = (uint32_t)(PX >> 8) & 255u, wy = (uint32_t)(PY >> 8) & 255u;
                    int x0 = ix < 0 ? 0 : ix, x1 = ix + 1 > R - 1 ? R - 1 : ix + 1, ya = iy < 0 ? 0 : iy, yb = iy + 1 > R - 1 ? R - 1 : iy + 1;
                    uint32_t t0 = old[ya * R + x0] * (256u - wx) + old[ya * R + x1] * wx;
                    uint32_t t1 = old[yb * R + x0] * (256u - wx) + old[yb * R + x1] * wx;
                    fb = (t0 * (256u - wy) + t1 * wy) >> 16;
                    fb = fb * 248u >> 8;             /* x 0.97 */
                    fb = fb > 49u ? fb - 49u : 0u;   /* - 0.012: the haze of repeated sampling dies, the echoes stay */
                }
                {
                    uint32_t lo = sw * 77u >> 8;     /* max(slow * 0.3, the feedback) */
                    if (fb < lo) fb = lo;
                    sw = (sw * (256u - mixk) + fb * mixk) >> 8;
                }
            }
            if (fa > 10240u) fa = 10240u;            /* the phosphor saturates at 2.5 */
            if (sw > 10240u) sw = 10240u;
            b = ((M.burn[i] * (bo >> 2)) >> 14) + (((fa + old[i]) * bi) >> 16);   /* (32 bit: burn < 2^14) */
            M.burn[i] = (uint16_t)(b > 16383u ? 16383u : b);
            M.fast[i] = (uint16_t)((fa * kf) >> 16);
            nw[i] = (uint16_t)((sw * ks) >> 16);
        }
    }
}

/* ------------------------------------------------------------------ the glow: a quarter, blurred */
static void glow_make(void)
{
    int x, y, k, pass;
    const uint16_t *sw = M.slow[sl];
    for (y = 0; y < G2; y++)
        for (x = 0; x < G2; x++) {
            int i = y * 2 * R + x * 2;
            uint32_t s = (uint32_t)M.fast[i] + M.fast[i + 1] + M.fast[i + R] + M.fast[i + R + 1] + sw[i] + sw[i + 1] + sw[i + R] + sw[i + R + 1];
            glow[y * G2 + x] = (uint16_t)(s >> 2 > 65535u ? 65535u : s >> 2);
        }
    for (pass = 0; pass < 2; pass++) {   /* a box of 5, twice each way */
        for (y = 0; y < G2; y++) {
            uint32_t s = 0;
            for (k = -2; k <= 2; k++) s += glow[y * G2 + pl_clampi(k, 0, G2 - 1)];
            for (x = 0; x < G2; x++) {
                gtmp[y * G2 + x] = (uint16_t)(s / 5u);
                s += glow[y * G2 + pl_clampi(x + 3, 0, G2 - 1)];
                s -= glow[y * G2 + pl_clampi(x - 2, 0, G2 - 1)];
            }
        }
        for (x = 0; x < G2; x++) {
            uint32_t s = 0;
            for (k = -2; k <= 2; k++) s += gtmp[pl_clampi(k, 0, G2 - 1) * G2 + x];
            for (y = 0; y < G2; y++) {
                glow[y * G2 + x] = (uint16_t)(s / 5u);
                s += gtmp[pl_clampi(y + 3, 0, G2 - 1) * G2 + x];
                s -= gtmp[pl_clampi(y - 2, 0, G2 - 1) * G2 + x];
            }
        }
    }
}

/* ------------------------------------------------------------------ the tube */
static float aeK = 1.0f;
static uint16_t aeHist[32];
static int glass_for = -1;
static uint16_t gsrc[R * R] PL_POOL;             /* the glass: which phosphor pixel each picture pixel shows */
static uint8_t gmask[R * R] PL_POOL;             /* its edge mask and vignette, 0..255 */

static void glass_map(void)
{
    int x, y, g = (int)(P(glass) * 100.0f + 0.5f);
    float cv = P(glass) * 2.0f;
    if (g == glass_for) return;
    glass_for = g;
    for (y = 0; y < R; y++)
        for (x = 0; x < R; x++) {
            float qx = (((float)x + 0.5f) / (float)R - 0.5f) * 2.0f / 0.96f, qy = (((float)y + 0.5f) / (float)R - 0.5f) * 2.0f / 0.96f;
            float r2 = qx * qx + qy * qy, k = 1.0f + cv * 0.12f * r2, ux = qx * k * 0.5f + 0.5f, uy = qy * k * 0.5f + 0.5f;
            float ex = smooth(0.0f, 0.035f, ux) * smooth(0.0f, 0.035f, 1.0f - ux), ey = smooth(0.0f, 0.035f, uy) * smooth(0.0f, 0.035f, 1.0f - uy);
            float m = ex * ey * (1.0f - 0.35f * r2);
            int sx = pl_clampi((int)(ux * (float)R), 0, R - 1), sy = pl_clampi((int)(uy * (float)R), 0, R - 1);
            gsrc[y * R + x] = (uint16_t)(sy * R + sx);
            gmask[y * R + x] = (uint8_t)pl_clampi((int)(m * 255.0f + 0.5f), 0, 255);
        }
}

/* the tone: the brightest channel compressed, the hue kept (no white-out) */
static float tone_k_exact(float m) { float t = 1.0f - pl_expf(-m * 1.15f); return m > 1e-5f ? t / m : 1.15f; }
/* the same from a table (0..16 in 64ths, linear between): no exp and no division a pixel; off by < 1e-5 */
#define TONE_N 1024
static float tone_tab[TONE_N + 2];
static void tone_init(void)
{
    int i;
    for (i = 0; i <= TONE_N + 1; i++) tone_tab[i] = tone_k_exact((float)i / 64.0f);
}
static inline float tone_k(float m)
{
    float x = m * 64.0f, t;
    int i;
    if (!(x < (float)TONE_N)) return tone_k_exact(m);
    if (x < 0.0f) x = 0.0f;
    i = (int)x;
    t = x - (float)i;
    return tone_tab[i] + (tone_tab[i + 1] - tone_tab[i]) * t;
}

#define DARK565 0x0020u                  /* (0.012, 0.02, 0.016) as RGB565: the glass where nothing is lit */
static void tube_rows(int y0, int y1)
{
    const int tube = (int)P(tube);
    const uint16_t *sw = M.slow[sl];
    const float conv = (0.006f + 0.02f * S.hi * P(react) + 0.01f * S.dg) * (float)R;
    const float ex = aeK / Q;
    uint16_t *o = pic[cur ^ 1];
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = 0; x < R; x++) {
            int i = y * R + x, s = gsrc[i], m = gmask[i];
            float fa, so, g, rr, gg, bb, mx, k, bu;
            uint32_t r5, g6, b5;
            if (!m || (blk_now && S.clr)) { o[i] = 0; continue; }   /* (blackout: black glass too) */
            if (tube != TU_P22 && !M.fast[s] && !sw[s] && !M.burn[s] && !glow[(s / R >> 1) * G2 + (s % R >> 1)]) {
                aeHist[0]++;                 /* nothing lit here: what the sum below gives for zero, at once */
                o[i] = DARK565;
                continue;
            }
            fa = (float)M.fast[s] * ex;
            so = (float)sw[s] * ex;
            g = (float)glow[(s / R >> 1) * G2 + (s % R >> 1)] * ex;
            switch (tube) {
            case TU_P31:
                rr = 0.18f * (fa + so) * 1.2f + 0.1f * g * 0.9f;
                gg = (fa + so) * 1.2f + 0.9f * g * 0.9f;
                bb = 0.42f * (fa + so) * 1.2f + 0.35f * g * 0.9f;
                if (fa > 1.6f) { float h = (fa - 1.6f) * 0.25f; rr += 0.8f * h; gg += h; bb += 0.85f * h; }
                break;
            case TU_P7:
                rr = 0.55f * fa * 1.5f + 0.62f * so * 1.25f + 0.5f * g * 0.9f;
                gg = 0.7f * fa * 1.5f + so * 1.25f + 0.8f * g * 0.9f;
                bb = fa * 1.5f + 0.18f * so * 1.25f + 0.5f * g * 0.9f;
                break;
            case TU_P4:
                rr = 0.86f * (fa + so) * 1.1f + 0.6f * g * 0.75f;
                gg = 0.92f * (fa + so) * 1.1f + 0.7f * g * 0.75f;
                bb = (fa + so) * 1.1f + g * 0.75f;
                break;
            default: {                   /* P22: three guns, drifting apart towards the edges */
                int sx = s % R, sy = s / R, dx = (int)((float)(sx - R / 2) * conv / (float)R), dy = (int)((float)(sy - R / 2) * conv / (float)R);
                int sr = pl_clampi(sy + dy, 0, R - 1) * R + pl_clampi(sx + dx, 0, R - 1);
                int sb = pl_clampi(sy - dy, 0, R - 1) * R + pl_clampi(sx - dx, 0, R - 1);
                rr = ((float)M.fast[sr] + (float)sw[sr]) * ex * 1.1f + g * 0.75f;
                gg = (fa + so) * 1.1f + g * 0.75f;
                bb = ((float)M.fast[sb] + (float)sw[sb]) * ex * 1.1f + g * 0.75f;
            } break;
            }
            mx = pl_maxf(rr, pl_maxf(gg, bb));
            k = tone_k(mx);
            {
                float t = mx * k, wcore = t > 0.92f ? (t - 0.92f) * 0.6f : 0.0f;
                int h = (int)(t * 31.99f);
                aeHist[h < 0 ? 0 : h > 31 ? 31 : h]++;
                rr = rr * k + wcore; gg = gg * k + wcore; bb = bb * k + wcore;
            }
            bu = pl_minf(1.0f, (float)M.burn[s] / Q * 0.35f);   /* what the tube remembers, a brownish print */
            rr += 0.30f * bu; gg += 0.24f * bu; bb += 0.14f * bu;
            {
                float mm = (float)m * (1.0f / 255.0f);
                rr = rr * mm + 0.012f; gg = gg * mm + 0.02f; bb = bb * mm + 0.016f;
            }
            r5 = (uint32_t)pl_clampi((int)(rr * 31.0f + 0.5f), 0, 31);
            g6 = (uint32_t)pl_clampi((int)(gg * 63.0f + 0.5f), 0, 63);
            b5 = (uint32_t)pl_clampi((int)(bb * 31.0f + 0.5f), 0, 31);
            o[i] = (uint16_t)(r5 << 11 | g6 << 5 | b5);
        }
}

/* the auto exposure: keeps the brightest tenth of the picture below ~0.8 of white (only darkens; lets go slowly) */
static void auto_exposure(void)
{
    int i, n = 0, acc = 0, lit = 0;
    for (i = 0; i < 32; i++) n += aeHist[i];
    for (i = 1; i < 32; i++) lit += aeHist[i];
    if (lit > 0) {
        int want = n - lit / 10;         /* the 90th percentile of the lit pixels */
        for (i = 0; i < 32; i++) { acc += aeHist[i]; if (acc >= want) break; }
        {
            float p90 = (float)i / 31.0f;
            if (p90 > 0.8f) aeK *= p90 > 0.95f ? 0.8f : 0.9f;
            else if (p90 < 0.66f) aeK = pl_minf(1.0f, aeK * 1.04f);
            if (aeK < 0.15f) aeK = 0.15f;
        }
    }
    pl_memset(aeHist, 0, sizeof aeHist);
}

/* ------------------------------------------------------------------ a picture in steps */
enum { ST_FADE, ST_PATH, ST_BEAM, ST_GLOW, ST_TUBE, ST_DONE, ST_EXPO, ST_GLASS };
static int stage, stage_row;

void pf_synth_reset(void)
{
    pl_memset(&M, 0, sizeof M);
    pl_memset(glow, 0, sizeof glow);
    pl_memset(pic, 0, sizeof pic);
    pl_memset(&beam, 0, sizeof beam);
    glass_for = -1;
    aeK = 1.0f;
    exK = 1.0f;
    stage = ST_DONE;
    tone_init();
}

void pf_synth_begin(const pf_vs_t *src, int n)
{
    S = *src;
    if (n < 1) n = 1;
    if (n > 8) n = 8;
    dt_ms = 16.0f * (float)n;
    dgT += dt_ms;
    tt = S.tt_hi * 16.0f + S.tt_lo;
    kickR = P(react) * S.kick;
    levR = P(react) * S.lv;
    inv_now = S.inv;
    blk_now = S.blk;
    stage = ST_FADE;
    stage_row = 0;
}

int pf_synth_work(int rows)
{
    switch (stage) {
    case ST_FADE: {
        int y1 = pl_mini(R, stage_row + rows * 4);
        fade_rows(stage_row, y1);
        stage_row = y1;
        if (stage_row >= R) { sl ^= 1; stage = ST_PATH; path_begin(); }
        return 0;
    }
    case ST_PATH:                        /* (path_begin when the fade starts) */
        if (path_step(rows * 120)) stage = ST_EXPO;
        return 0;
    case ST_EXPO:
        exposure();
        beam_i = 0;
        stage = ST_BEAM;
        return 0;
    case ST_BEAM:
        beam_points(beam_i + rows * 60);
        if (beam_i >= npath) { stage = ST_GLOW; }
        return 0;
    case ST_GLOW:
        glow_make();
        stage = ST_GLASS;
        return 0;
    case ST_GLASS:
        glass_map();
        stage = ST_TUBE;
        stage_row = 0;
        return 0;
    case ST_TUBE: {
        int y1 = pl_mini(R, stage_row + rows * 3);
        tube_rows(stage_row, y1);
        stage_row = y1;
        if (stage_row >= R) { auto_exposure(); stage = ST_DONE; return 1; }
        return 0;
    }
    default: return 1;
    }
}

void pf_synth_show(void) { cur ^= 1; }
int pf_synth_stage(void) { return stage; }

void pf_synth_frame(const pf_vs_t *s, int n)
{
    pf_synth_begin(s, n);
    while (!pf_synth_work(64)) {}
    pf_synth_show();
}

void pf_synth_rows(uint16_t *out, int y0, int n, int w)
{
    int y, x;
    const uint16_t *p = pic[cur];
    for (y = y0; y < y0 + n; y++) {
        const uint16_t *row = &p[(y >> 1) * R];
        uint16_t *o = out + (y - y0) * w;
        for (x = 0; x < w; x++) {
            uint16_t c = row[x >> 1];
            if (y & 1) c = (uint16_t)((c >> 1 & 0x7BEFu) + (c >> 2 & 0x39E7u) + (c >> 3 & 0x18E3u));   /* x 7/8: scanlines */
            if (inv_now) c = (uint16_t)~c;
            o[x] = c;
        }
    }
}

/* ------------------------------------------------------------------ the parameter stream */
#define NFIELD (PF_NP + 6 + PF_NWAVE + 3)
static pf_field_t FIELDS[NFIELD];
static char wave_names[PF_NWAVE][4];
static int fields_made;

static void fields_make(void)
{
    int i, k = 0;
    for (i = 0; i < PF_NP; i++, k++) {
        FIELDS[k].name = pf_param[i].id;
        FIELDS[k].off = (uint16_t)(offsetof(pf_vs_t, p) + (size_t)i * sizeof(float));
        FIELDS[k].kind = pf_param[i].kind == PK_F ? PF_F_FLOAT : PF_F_BYTE;
        FIELDS[k].lo = pf_param[i].lo;
        FIELDS[k].hi = pf_param[i].hi;
    }
#define FL(nm, member, l, h) FIELDS[k].name = nm; FIELDS[k].off = (uint16_t)offsetof(pf_vs_t, member); \
    FIELDS[k].kind = PF_F_FLOAT; FIELDS[k].lo = l; FIELDS[k].hi = h; k++;
    FL("tt_hi", tt_hi, 0.0f, 16383.0f)
    FL("tt_lo", tt_lo, 0.0f, 16.0f)
    FL("lv", lv, 0.0f, 2.0f)
    FL("hi", hi, 0.0f, 2.0f)
    FL("kick", kick, 0.0f, 1.0f)
    FL("dg", dg, 0.0f, 1.6f)
    for (i = 0; i < PF_NWAVE; i++) {
        wave_names[i][0] = 'w';
        wave_names[i][1] = (char)('0' + i / 10);
        wave_names[i][2] = (char)('0' + i % 10);
        wave_names[i][3] = 0;
        FIELDS[k].name = wave_names[i];
        FIELDS[k].off = (uint16_t)(offsetof(pf_vs_t, wave) + (size_t)i * sizeof(float));
        FIELDS[k].kind = PF_F_FLOAT;
        FIELDS[k].lo = -1.0f;
        FIELDS[k].hi = 1.0f;
        k++;
    }
#undef FL
#define BY(nm, member) FIELDS[k].name = nm; FIELDS[k].off = (uint16_t)offsetof(pf_vs_t, member); FIELDS[k].kind = PF_F_BYTE; \
    FIELDS[k].lo = 0.0f; FIELDS[k].hi = 0.0f; k++;
    BY("inv", inv)
    BY("clr", clr)
    BY("blk", blk)
#undef BY
    fields_made = 1;
}

int pf_fields(const pf_field_t **f)
{
    if (!fields_made) fields_make();
    *f = FIELDS;
    return NFIELD;
}

/* a field's value as 0..16383 / from it: bytes of the state are bytes, the patch's whole numbers and choices floats */
static uint32_t field_get(const pf_field_t *f, const pf_vs_t *s)
{
    const uint8_t *base = (const uint8_t *)s;
    float x;
    if (f->kind == PF_F_BYTE && f->off >= sizeof s->p)   /* (p is first) */
        return base[f->off];
    pl_memcpy(&x, base + f->off, sizeof x);
    if (f->kind == PF_F_BYTE) return (uint32_t)pl_clampi((int)(x + 0.5f), 0, 16383);
    x = pl_clampf((x - f->lo) / (f->hi - f->lo), 0.0f, 1.0f);
    return (uint32_t)(int32_t)(x * 16383.0f + 0.5f);
}

static void field_set(const pf_field_t *f, pf_vs_t *s, uint32_t v)
{
    uint8_t *base = (uint8_t *)s;
    float x;
    if (f->kind == PF_F_BYTE && f->off >= sizeof s->p)   /* (p is first) */ {
        base[f->off] = (uint8_t)v;
        return;
    }
    x = f->kind == PF_F_BYTE ? (float)(int32_t)v : f->lo + (f->hi - f->lo) * (float)(int32_t)v / 16383.0f;
    pl_memcpy(base + f->off, &x, sizeof x);
}

uint32_t pf_pack(uint8_t *m, const pf_vs_t *s, uint32_t frame)
{
    uint32_t n = 0;
    int i;
    if (!fields_made) fields_make();
    m[n++] = 0xF0u; m[n++] = 0x7Du; m[n++] = 'F'; m[n++] = 'S'; m[n++] = 0x32u;
    m[n++] = PF_PACK_VERSION;
    m[n++] = (uint8_t)(frame & 127u);
    m[n++] = (uint8_t)((frame >> 7) & 127u);
    for (i = 0; i < NFIELD; i++) {
        uint32_t v = field_get(&FIELDS[i], s);
        if (v > 16383u) v = 16383u;
        m[n++] = (uint8_t)(v & 127u);
        m[n++] = (uint8_t)(v >> 7);
    }
    m[n++] = 0xF7u;
    return n;
}

int pf_unpack(pf_vs_t *s, uint32_t *frame, const uint8_t *m, uint32_t n)
{
    uint32_t k = 8;
    int i;
    if (!fields_made) fields_make();
    if (n != 9u + 2u * (uint32_t)NFIELD || m[0] != 0xF0u || m[4] != 0x32u || m[5] != PF_PACK_VERSION) return 0;
    *frame = (uint32_t)m[6] | (uint32_t)m[7] << 7;
    for (i = 0; i < NFIELD; i++, k += 2) field_set(&FIELDS[i], s, (uint32_t)m[k] | (uint32_t)m[k + 1] << 7);
    return 1;
}
