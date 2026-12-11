/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the intro, ~4.5 s, as an old tube monitor comes on. A dot, a line, the screen opens; the tube's bezel
 * is traced, its scanlines glow up; a beam writes a 3:2 Lissajous figure, slowly at first (a comet with a phosphor
 * trail), then steady and turning; the wordmark drops in letter by letter, a small raised FM after it, the rule and
 * the two lines under it (the layout of PlayLoop FM's logo); then the tube switches off: line, dot, dark, and the app
 * shows. Any key skips to the switch-off. Phosphor green with a glow, white-hot where brightest, scanlines. */
#include "pf_splash.h"
#include "pf_app.h"
#include "pl_gfx.h"
#include "pl_math.h"
#include "pl_port.h"
#include "pf_synth.h"

#define W 240
#define GW2 120

/* the timeline, ms */
#define T_LINE 220.0f            /* dot -> line */
#define T_OPEN 420.0f            /* line -> screen */
#define T_BEZ0 350.0f
#define T_BEZ1 1050.0f
#define T_BEAM 1000.0f
#define T_STEADY 1900.0f
#define T_WORD 1950.0f
#define T_OFF 3950.0f            /* the switch-off starts */
#define T_FLAT 4180.0f           /* .. a line */
#define T_DOT 4380.0f            /* .. a dot */
#define T_END 4600.0f

/* the logo's geometry (the 240 x 240 hub image) */
#define BX 66
#define BY 20
#define BW 108
#define BH 96
#define BR 14
#define WY 140

/* the buffers: the beam engine's, which does not run during the intro (pf_synth_scratch) */
static uint8_t *S;                       /* this picture's brightness, W x W */
static uint8_t *B;                       /* the beam's phosphor (decays), W x W */
static uint8_t *G;                       /* the glow, at half size */
static uint8_t *T;                       /* (the blur's other buffer) */
static uint32_t t0, last;
static float tm, beam_t, beam_ph;
static int active, skipped;
static float sx = 0.0f, sy = 0.0f, flash;    /* the tube's raster: width, height (0..1), the switch-on glow */
static uint8_t keyled;                    /* the white key under the beam */

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static float ph(float a, float b) { return clamp01((tm - a) / (b - a)); }
static float expo_out(float t) { return t >= 1.0f ? 1.0f : 1.0f - pl_exp2f(-10.0f * t); }
static float ease_io(float t) { return t < 0.5f ? 4.0f * t * t * t : 1.0f - 4.0f * (1.0f - t) * (1.0f - t) * (1.0f - t); }

static void put(uint8_t *L, int x, int y, int v)
{
    if (x < 0 || y < 0 || x >= W || y >= W) return;
    if (L[y * W + x] < v) L[y * W + x] = (uint8_t)v;
}
static void rect(int x, int y, int w, int h, int v)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) put(S, i, j, v);
}

/* the bezel: a rounded rectangle traced up to fraction f of its perimeter, 2 px */
static void bezel(float f)
{
    const float straight_w = (float)(BW - 2 * BR), straight_h = (float)(BH - 2 * BR), arc = 1.5707963f * (float)BR;
    float per = 2.0f * straight_w + 2.0f * straight_h + 4.0f * arc, len = f * per, s;
    for (s = 0.0f; s < len; s += 0.5f) {
        float d = s, x, y, a;
        int seg;
        /* top edge (left to right), top-right arc, right edge, bottom-right arc, bottom (right to left), ... */
        for (seg = 0; seg < 8; seg++) {
            float L = seg & 1 ? arc : (seg & 2 ? straight_h : straight_w);
            if (d <= L) break;
            d -= L;
        }
        switch (seg) {
        case 0: x = BX + BR + d; y = BY; break;
        case 1: a = d / (float)BR; x = BX + BW - 1 - BR + pl_sinf(a) * BR; y = BY + BR - pl_cosf(a) * BR; break;
        case 2: x = BX + BW - 1; y = BY + BR + d; break;
        case 3: a = d / (float)BR; x = BX + BW - 1 - BR + pl_cosf(a) * BR; y = BY + BH - 1 - BR + pl_sinf(a) * BR; break;
        case 4: x = BX + BW - 1 - BR - d; y = BY + BH - 1; break;
        case 5: a = d / (float)BR; x = BX + BR - pl_sinf(a) * BR; y = BY + BH - 1 - BR + pl_cosf(a) * BR; break;
        case 6: x = BX; y = BY + BH - 1 - BR - d; break;
        default: a = d / (float)BR; x = BX + BR - pl_cosf(a) * BR; y = BY + BR - pl_sinf(a) * BR; break;
        }
        {   /* 2 px, inward */
            int ix = (int)x, iy = (int)y, ox = ix < BX + BW / 2 ? 1 : -1, oy = iy < BY + BH / 2 ? 1 : -1;
            put(S, ix, iy, 235);
            put(S, ix + ox, iy, 235);
            put(S, ix, iy + oy, 235);
            put(S, ix + ox, iy + oy, 235);
        }
    }
}

/* the beam: from t0 to t1 along the figure (2 pi a turn) */
static void beam(float a, float b, float phase)
{
    const float cx = BX + BW / 2.0f, cy = BY + BH / 2.0f;
    float t, dt = 2.0f * PL_PI / 1400.0f;
    for (t = a; t < b; t += dt) {
        int x = (int)(cx + 40.0f * pl_sinf(3.0f * t + 1.5707963f + phase)), y = (int)(cy + 34.0f * pl_sinf(2.0f * t));
        put(B, x, y, 255);
        put(B, x + 1, y, 255);
        keyled = (uint8_t)((x - BX) * 16 / BW);
    }
}

/* the glow: the picture at half size (max of 2 x 2), box-blurred twice (radius 3) */
static void blur(uint8_t *dst, const uint8_t *src, int horiz)
{
    int i, j, k;
    for (j = 0; j < GW2; j++) {
        int sum = 0;
        for (k = -3; k <= 3; k++) {
            int i2 = k < 0 ? 0 : k;
            sum += horiz ? src[j * GW2 + i2] : src[i2 * GW2 + j];
        }
        for (i = 0; i < GW2; i++) {
            int ia = i - 3 < 0 ? 0 : i - 3, ib = i + 4 >= GW2 ? GW2 - 1 : i + 4;
            if (horiz) { dst[j * GW2 + i] = (uint8_t)(sum / 7); sum += src[j * GW2 + ib] - src[j * GW2 + ia]; }
            else { dst[i * GW2 + j] = (uint8_t)(sum / 7); sum += src[ib * GW2 + j] - src[ia * GW2 + j]; }
        }
    }
}

static void glow(void)
{
    int i, j;
    for (j = 0; j < GW2; j++)
        for (i = 0; i < GW2; i++) {
            const uint8_t *p = &S[j * 2 * W + i * 2];
            uint8_t m = p[0] > p[1] ? p[0] : p[1], n = p[W] > p[W + 1] ? p[W] : p[W + 1];
            G[j * GW2 + i] = m > n ? m : n;
        }
    blur(T, G, 1);
    blur(G, T, 0);
    blur(T, G, 1);
    blur(G, T, 0);
}

void pf_splash_start(uint32_t ms)
{
    uint8_t *m = (uint8_t *)pf_synth_scratch(2u * W * W + 2u * GW2 * GW2);
    if (!m) return;                      /* (no intro) */
    S = m; B = S + W * W; G = B + W * W; T = G + GW2 * GW2;
    t0 = last = ms;
    tm = 0.0f;
    beam_t = 0.0f;
    beam_ph = 0.0f;
    active = 1;
    skipped = 0;
    pl_memset(B, 0, (size_t)W * W);
}

int pf_splash_active(void) { return active; }

int pf_splash_update(uint32_t ms, int any_key)
{
    float dt;
    if (!active) return 0;
    tm = pl_u2f(ms - t0);
    if (any_key && !skipped && tm < T_OFF) {             /* a key: to the switch-off */
        skipped = 1;
        t0 = ms - pl_f2u(T_OFF);
        tm = T_OFF;
    }
    if (tm >= T_END) { active = 0; return 0; }
    dt = pl_u2f(ms - last);
    last = ms;
    if (dt > 60.0f) dt = 60.0f;

    /* the raster: on (dot, line, screen), off (line, dot) */
    if (tm < T_OFF) {
        sx = expo_out(ph(0.0f, T_LINE));
        sy = 0.012f + 0.988f * ease_io(ph(T_LINE, T_OPEN));
        flash = 1.0f - ph(T_LINE, 750.0f);
    } else {
        sy = 0.012f + 0.988f * (1.0f - ease_io(ph(T_OFF, T_FLAT)));
        sx = 1.0f - ease_io(ph(T_FLAT, T_DOT));
        if (sx < 0.02f) sx = 0.02f;
        flash = ph(T_OFF, T_FLAT) * (1.0f - ph(T_DOT, T_END));
    }

    /* the beam's phosphor fades (~25 % a 20 ms) and the beam writes on */
    {
        int i, k = (int)(dt / 20.0f * 64.0f);           /* the decay this step, /256 */
        int keep = 256 - (k > 255 ? 255 : k);
        for (i = 0; i < W * W; i++) B[i] = (uint8_t)((B[i] * keep) >> 8);
    }
    if (tm >= T_BEAM) {
        float sp = 0.5f + 5.5f * ph(T_BEAM, T_STEADY) * ph(T_BEAM, T_STEADY);   /* turns a second */
        float a = beam_t, b;
        if (tm >= T_STEADY) sp = 6.3f;                   /* a whole figure every frame: steady */
        b = a + sp * 2.0f * PL_PI * dt * 0.001f;
        if (tm >= T_STEADY && b - a < 2.0f * PL_PI) b = a + 2.0f * PL_PI;
        beam_ph = tm >= T_STEADY ? (tm - T_STEADY) * 0.0011f : 0.0f;   /* then it turns */
        beam(a, b, beam_ph);
        beam_t = b;
        if (beam_t > 2000.0f * PL_PI) beam_t -= 2000.0f * PL_PI;
    }

    /* this picture */
    pl_memset(S, 0, (size_t)W * W);
    if (flash > 0.0f) {                                  /* the raster's own glow while it switches */
        int v = (int)(flash * 120.0f);
        rect(0, 0, W, W, v);
    }
    if (tm >= T_BEZ0) {
        float f = ease_io(ph(T_BEZ0, T_BEZ1)), s = ph(900.0f, 1300.0f);
        bezel(f);
        if (tm >= T_BEZ1 - 50.0f) {                      /* the feet */
            rect(BX + 15, BY + BH + 3, 6, 6, 200);
            rect(BX + BW - 21, BY + BH + 3, 6, 6, 200);
        }
        if (s > 0.0f) {                                  /* the scanlines inside the screen */
            int y, v = (int)(30.0f * s);
            for (y = BY + 6; y < BY + BH - 6; y += 3) rect(BX + 8, y, BW - 16, 1, v);
        }
    }
    {   /* the beam's phosphor into the picture */
        int i;
        for (i = 0; i < W * W; i++) if (B[i] > S[i]) S[i] = B[i];
    }
    if (tm >= T_WORD) {                                  /* the wordmark, as PlayLoop FM's: drop in letter by letter */
        static const char *WORD = "PHOSPHOR", *TAG = "VIDEO SYNTH\nFOR THE FM-1";
        const int ws = 4, w = (8 * 4 - 1) * ws, wx = (W - w) / 2;
        int i, x, y;
        g_noclip();
        g_clear(C_PAPER);
        for (i = 0; i < 8; i++) {
            float t = ph(T_WORD + (float)i * 50.0f, T_WORD + 150.0f + (float)i * 50.0f);
            if (t > 0.0f) {
                char ch[2];
                ch[0] = WORD[i];
                ch[1] = 0;
                g_caps(ch, wx + i * 4 * ws, WY - (int)((1.0f - expo_out(t)) * 6.0f + 0.5f), ws, C_INK);
            }
        }
        {
            float t = ph(T_WORD + 420.0f, T_WORD + 560.0f);
            if (t > 0.0f) g_caps("FM", wx + w + 4, WY - (int)((1.0f - expo_out(t)) * 4.0f + 0.5f), 2, C_INK);
        }
        {
            int lw = (int)((float)w * expo_out(ph(T_WORD + 400.0f, T_WORD + 750.0f)) + 0.5f);
            if (lw > 0) g_fill(wx, WY + 5 * ws + 7, lw, 1, C_INK);
        }
        {   /* the two lines typed out, spaced to the wordmark's width */
            int n = (int)((tm - (T_WORD + 500.0f)) / 28.0f), k = 0, line = 0, col = 0;
            const char *c;
            for (c = TAG; *c && k < n; c++, k++) {
                char ch[2];
                if (*c == '\n') { line++; col = 0; continue; }
                ch[0] = *c;
                ch[1] = 0;
                g_caps(ch, wx + (col * (w - 6) * 2 + 11) / 22, WY + 5 * ws + 14 + line * 14, 2, C_INK);
                col++;
            }
        }
        if (tm >= T_WORD + 1100.0f) {                    /* the version, small, at the bottom */
            const char *v = plat_version();
            while (*v && !(*v >= '0' && *v <= '9')) v++;
            g_caps_c(v, W / 2, 225, 1, C_INK);
        }
        for (y = 130; y < W; y++)
            for (x = 0; x < W; x++)
                if (g_fb[y * GSTRIDE + (x >> 3)] & (0x80u >> (x & 7))) put(S, x, y, y >= 220 ? 150 : 235);
    }
    glow();
    return 1;
}

/* the white key under the beam while it writes, then all of them glowing; all lit as the tube switches off */
void pf_splash_leds(uint8_t *leds, int nbtn, const uint8_t *wk)
{
    int i;
    for (i = 0; i < NLEDS; i++) leds[i] = LED_OFF;
    if (tm >= T_BEAM && tm < T_WORD) leds[nbtn + wk[keyled & 15u]] = LED_ON;
    if (tm >= T_WORD) for (i = 0; i < 16; i++) leds[nbtn + wk[i]] = (int)((tm - T_WORD) / 50.0f) >= i ? LED_GLOW : LED_OFF;
    if (tm >= T_OFF && tm < T_DOT) for (i = 0; i < NLEDS; i++) leds[i] = LED_ON;
}

static inline uint32_t c8(int v) { return v > 255 ? 255u : (uint32_t)v; }

void pf_splash_rows(uint16_t *out, int y0, int n)
{
    int y, x;
    for (y = y0; y < y0 + n; y++) {
        uint16_t *o = out + (y - y0) * W;
        float fy = ((float)y + 0.5f - 120.0f) / sy;
        int sy_row = (int)(120.0f + fy), on = fy >= -120.0f && fy < 120.0f;
        int half = (int)(sx * 120.0f + 0.5f);
        for (x = 0; x < W; x++) {
            int v = 0, g = 0;
            if (on && x >= 120 - half && x < 120 + half) {
                int sxp = (int)(120.0f + ((float)x + 0.5f - 120.0f) / sx);
                if (sxp >= 0 && sxp < W) {
                    v = S[sy_row * W + sxp];
                    g = G[(sy_row >> 1) * GW2 + (sxp >> 1)];
                }
                if (sy < 0.05f) v = v > 230 ? v : 230;   /* the line itself */
            }
            {
                uint32_t r = c8((v * 40 + g * 30) / 255 + (v > 245 ? 110 : 0));
                uint32_t gg = c8((v * 255 + g * 190) / 255);
                uint32_t b = c8((v * 100 + g * 70) / 255 + (v > 245 ? 70 : 0));
                if (y & 1) { r = r * 7 / 8; gg = gg * 7 / 8; b = b * 7 / 8; }   /* scanlines */
                o[x] = (uint16_t)((r >> 3) << 11 | (gg >> 2) << 5 | (b >> 3));
            }
        }
    }
}
