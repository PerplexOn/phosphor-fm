/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the app. The controls (eight pages: X, Y, Z, MOD, SCAN, SHAPE, FEEDBACK, TUBE), eight scenes, the
 * dice, the performance keys, the clock (free, or the tempo of MIDI clock), the audio analysis (kick, level, highs,
 * the waveform) that moves the picture, the overlay and the LEDs. Each frame it turns the knobs into the beam
 * engine's state (pf_synth.h), which the FM-1 renders and the HD viewer receives. */
#include "pf_app.h"
#include "pf_splash.h"
#include "pf_synth.h"
#include "pl_gfx.h"
#include "pl_math.h"
#include "pl_port.h"

uint8_t pf_leds[NLEDS];
int pf_dirty_y0, pf_dirty_y1;

static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

/* ------------------------------------------------------------------ pages */
#define NPAGE 8
#define NO 255
typedef struct { const char *name; uint8_t knob[8], algo, presets; } page_t;
static const page_t PAGES[NPAGE] = {
    {"OSC X", {P_xr, P_xd, P_xf, P_xa, NO, NO, NO, NO}, P_xs, NO},
    {"OSC Y", {P_yr, P_yd, P_yf, P_ya, NO, NO, NO, NO}, P_ys, NO},
    {"OSC Z", {P_zr, P_zd, P_zw, P_zg, NO, NO, NO, NO}, P_zs, NO},
    {"MOD", {P_mr, P_md, P_ma, NO, NO, NO, NO, NO}, P_ms, NO},
    {"SCAN", {P_lines, P_disp, P_zmod, P_ff, P_fs, P_fw, NO, NO}, P_scan, P_fg},
    {"SHAPE", {P_sym, P_echo, P_edel, P_size, P_tilt, P_rx, P_ry, P_persp}, P_mir, NO},
    {"FEEDBACK", {P_fbm, P_fbz, P_fbr, P_fbx, P_fby, NO, NO, NO}, NO, NO},
    {"TUBE", {P_persist, P_focus, P_gain, P_yoke, P_sag, P_burn, P_glass, P_react}, P_tube, NO},
};
static const char *const SHAPE_NAME[PF_NSHAPE] = {"SINE", "TRIANGLE", "SAW", "SQUARE", "AUDIO"};
static const char *const SCAN_NAME[PF_NSCAN] = {"VECTOR", "RASTER", "POLAR", "GRID"};
static const char *const GEOM_NAME[PF_NGEOM] = {"LINES", "RINGS", "SPOKES", "CHECKER"};
static const char *const TUBE_NAME[PF_NTUBE] = {"P31 GREEN", "P7 AFTERGLOW", "P4 WHITE", "P22 COLOUR"};

typedef struct { float p[PF_NP]; } scene_t;
static scene_t now_s, target;            /* the knobs now; where a recalled scene glides to */
static int gliding;

/* ------------------------------------------------------------------ the scenes (docs/beam.html's SCENES) */
#define NSCENE 8
typedef struct { uint8_t id; float v; } ov_t;
#define END {255, 0.0f}
static const ov_t F1[] = {   /* LISSAJOUS */
    {P_xr, 3}, {P_yr, 2}, {P_xd, 0.08f}, {P_ma, 0.5f}, {P_rx, 0.2f}, {P_ry, 0.15f}, {P_tube, TU_P7}, {P_persist, 0.55f}, END};
static const ov_t F2[] = {   /* RUTT-ETRA */
    {P_scan, SC_RASTER}, {P_lines, 34}, {P_disp, 0.6f}, {P_zmod, 0.75f}, {P_fg, GE_RINGS}, {P_ff, 0.35f}, {P_fs, 0.35f},
    {P_tilt, 0.55f}, {P_rx, 0}, {P_ry, 0.06f}, {P_persp, 0.7f}, {P_size, 1.05f}, {P_tube, TU_P31}, {P_persist, 0.3f},
    {P_xa, 0.1f}, {P_ya, 0.15f}, {P_yr, 3}, {P_ma, 0}, END};
static const ov_t F3[] = {   /* MANDALA */
    {P_xr, 5}, {P_yr, 2}, {P_xd, 0.04f}, {P_yd, -0.03f}, {P_sym, 6}, {P_mir, 1}, {P_ma, 0.15f}, {P_rx, 0}, {P_ry, 0},
    {P_xa, 0.75f}, {P_ya, 0.25f}, {P_size, 1.0f}, {P_tube, TU_P22}, {P_persist, 0.35f}, {P_xf, 0.2f}, {P_gain, 0.3f},
    {P_focus, 0.2f}, END};
static const ov_t F4[] = {   /* TUNNEL */
    {P_scan, SC_POLAR}, {P_lines, 10}, {P_disp, 0.35f}, {P_fg, GE_SPOKES}, {P_ff, 0.5f}, {P_fs, 0.5f}, {P_fbm, 0.9f},
    {P_fbz, 0.6f}, {P_fbr, 0.25f}, {P_rx, 0}, {P_ry, 0}, {P_ma, 0}, {P_xa, 0.4f}, {P_xr, 5}, {P_tube, TU_P31},
    {P_persist, 0.6f}, {P_size, 0.4f}, {P_gain, 0.25f}, END};
static const ov_t F5[] = {   /* HALFTONE */
    {P_scan, SC_RASTER}, {P_lines, 46}, {P_disp, 0.3f}, {P_zmod, 0.9f}, {P_fg, GE_CHECKER}, {P_ff, 0.55f}, {P_fs, 0.25f},
    {P_zs, SH_SQR}, {P_zr, 60}, {P_zg, 0.85f}, {P_zw, 0.45f}, {P_tilt, 0.2f}, {P_rx, 0}, {P_ry, 0}, {P_ma, 0},
    {P_xa, 0}, {P_ya, 0}, {P_tube, TU_P4}, {P_persist, 0.35f}, {P_size, 1.1f}, END};
static const ov_t F6[] = {   /* DEGAUSS */
    {P_scan, SC_POLAR}, {P_lines, 12}, {P_disp, 0.5f}, {P_fg, GE_RINGS}, {P_ff, 0.7f}, {P_fs, -0.4f}, {P_xa, 0.5f},
    {P_xr, 6}, {P_ya, 0.2f}, {P_yr, 2}, {P_rx, 0}, {P_ry, 0}, {P_ma, 0}, {P_tube, TU_P22}, {P_yoke, 0.7f},
    {P_persist, 0.45f}, END};
static const ov_t F7[] = {   /* VORTEX */
    {P_xs, SH_TRI}, {P_xr, 2}, {P_ys, SH_SIN}, {P_yr, 3}, {P_xd, 0.2f}, {P_ma, 0.3f}, {P_sym, 3}, {P_fbm, 0.85f},
    {P_fbz, -0.25f}, {P_fbr, 0.6f}, {P_rx, 0.1f}, {P_ry, 0.1f}, {P_size, 0.55f}, {P_tube, TU_P7}, {P_persist, 0.7f},
    {P_xa, 0.7f}, {P_ya, 0.7f}, END};
static const ov_t F8[] = {   /* SCOPE */
    {P_xs, SH_AUDIO}, {P_ys, SH_AUDIO}, {P_xr, 1}, {P_yr, 1}, {P_xa, 0.9f}, {P_ya, 0.9f}, {P_ma, 0}, {P_rx, 0}, {P_ry, 0},
    {P_tube, TU_P31}, {P_persist, 0.5f}, {P_focus, 0.25f}, END};
static const ov_t *const FACTORY[NSCENE] = {F1, F2, F3, F4, F5, F6, F7, F8};
static const char *const SCENE_NAME[NSCENE] = {"LISSAJOUS", "RUTT-ETRA", "MANDALA", "TUNNEL", "HALFTONE", "DEGAUSS",
                                               "VORTEX", "SCOPE"};
/* the eight scenes as one record: what plat_store keeps over a power-off (PFS2: the beam engine's patch) */
#define STORE_MAGIC PF_STORE_MAGIC
static struct {
    uint32_t magic, len, sum;
    uint8_t mine[NSCENE];                /* 1: a scene stored by hand (shown as PATCH n) */
    scene_t sc[NSCENE];
} rec;
#define scenes rec.sc
static int scene_cur;
static uint32_t factory_ask;             /* SAVE + HOME once: asks; again within 3 s: the factory scenes back */

static void scene_defaults(scene_t *s)
{
    int i;
    for (i = 0; i < PF_NP; i++) s->p[i] = pf_param[i].def;
}

static uint32_t rec_sum(void)            /* FNV-1a over everything after the sum */
{
    const uint8_t *b = (const uint8_t *)&rec.mine;
    uint32_t h = 2166136261u, i, n = (uint32_t)sizeof rec - (uint32_t)((const uint8_t *)&rec.mine - (const uint8_t *)&rec);
    for (i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static void scene_factory(scene_t *s, int k)
{
    const ov_t *o;
    scene_defaults(s);
    for (o = FACTORY[k]; o->id != 255u; o++) s->p[o->id] = o->v;
}

static const char *scene_name(int k)
{
    static char b[12];
    if (!rec.mine[k]) return SCENE_NAME[k];
    pl_memcpy(b, "PATCH ", 6);
    b[6] = (char)('1' + k);
    b[7] = 0;
    return b;
}

/* the scenes from the flash (else the factory ones); a stored scene's values are checked, so a record of an
 * older build can never put a knob out of its range (a PFS1 record of 0.2 is not read: the factory scenes) */
static void scenes_load(void)
{
    int i, k;
    if (plat_load(&rec, sizeof rec) == 0 && rec.magic == STORE_MAGIC && rec.len == sizeof rec && rec.sum == rec_sum()) {
        for (k = 0; k < NSCENE; k++) {
            if (!rec.mine[k]) { scene_factory(&scenes[k], k); continue; }
            for (i = 0; i < PF_NP; i++) {
                float v = scenes[k].p[i];
                if (!(v >= pf_param[i].lo && v <= pf_param[i].hi)) scenes[k].p[i] = pf_param[i].def;
            }
        }
        return;
    }
    pl_memset(&rec, 0, sizeof rec);
    for (k = 0; k < NSCENE; k++) scene_factory(&scenes[k], k);
}

/* the record into the flash: 0 saved, 1 kept (a PlayLoop song lives in that sector), else failed */
static int scenes_save(void)
{
    rec.magic = STORE_MAGIC;
    rec.len = sizeof rec;
    rec.sum = rec_sum();
    return plat_store(&rec, sizeof rec);
}

static const char *save_text(int rc) { return rc == 0 ? "SAVED" : rc == 1 ? "NO FREE SECTOR" : "SAVE FAILED"; }

static void glide_to(const scene_t *s);
static void hud_show(const char *a, const char *b, float bar);

/* ------------------------------------------------------------------ the scenes over USB (the HD page's SCENES) */
int pf_scene_get(int k, float *v)
{
    const scene_t *s = k == PF_SCENE_NOW ? (gliding ? &target : &now_s) : &scenes[k < 0 || k >= NSCENE ? 0 : k];
    pl_memcpy(v, s->p, sizeof s->p);
    return k >= 0 && k < NSCENE ? rec.mine[k] : 0;
}

/* a scene from the page: values out of range (or not numbers) are the default, so a file can never put a knob
 * out of its range; a file of an older build (fewer values) gets the defaults for the rest */
int pf_scene_put(int k, const float *v, int n)
{
    scene_t s, keep;
    uint8_t was;
    int i, rc;
    if (k != PF_SCENE_NOW && (k < 0 || k >= NSCENE)) return 3;
    scene_defaults(&s);
    for (i = 0; i < n && i < PF_NP; i++) {
        const pf_param_t *q = &pf_param[i];
        float x = v[i];
        if (x >= q->lo && x <= q->hi) s.p[i] = q->kind == PK_F ? x : pl_floorf(x + 0.5f);
    }
    if (k == PF_SCENE_NOW) {                 /* play it: it glides in like a recalled scene, nothing is stored */
        glide_to(&s);
        hud_show("SCENE LOADED", "", -1.0f);
        return 0;
    }
    keep = scenes[k];
    was = rec.mine[k];
    scenes[k] = s;
    rec.mine[k] = 1;
    rc = scenes_save();
    if (rc) { scenes[k] = keep; rec.mine[k] = was; }   /* not in the flash: not stored at all */
    hud_show(save_text(rc), rc ? "" : scene_name(k), -1.0f);
    return rc;
}

/* ------------------------------------------------------------------ performance keys (white 9..16, held) */
enum { K_SLAM, K_WARP, K_INVERT, K_SCRAMBLE, K_DEGAUSS, K_TEAR, K_STROBE, K_BLACK, NPERF };
static const char *const PERF_NAME[NPERF] = {"SLAM", "WARP", "INVERT", "SCRAMBLE", "DEGAUSS", "TEAR", "STROBE",
                                             "BLACKOUT"};
/* their envelopes: SLAM a hit that dies away, WARP a ramp while held, STROBE a flash, TEAR the current glitch;
 * SCRAMBLE's ratios. All of them only bend the patch the engine gets (vs.p), so the HD viewer shows them too. */
static float slam_e, warp_e, strobe_e, tear_ms, tear_tilt, tear_shx, tear_bend;
static int scr_x = 3, scr_y = 2;
static uint32_t beat_kicks, beat_qtr, beat_ms, perf_new, strobe_8th, strobe_free;

/* ------------------------------------------------------------------ state */
static int page, hud_on = 1, running = 1;
static uint32_t perf, prev_keys, prev_buttons, now_ms, last_ms;
static uint16_t master = 800;
static uint32_t frame_no;                /* logical frames so far */
static uint32_t rendered_frame;          /* the frame the last picture covered up to */
static pf_vs_t vs;                       /* the engine's state this frame */
static float tt;                         /* the scene's time, seconds (at SPEED) */
static float dg_s = 9.0f;                /* seconds since the degauss coil fired */
static int first = 1;
static pl_rng_t rng = {0x2545F491u};

/* audio analysis (audio interrupt); and the waveform: every 4th sample, the last 128 */
static float sr = 44100.0f;
static float a_low, a_high, k_atk, k_rel, k_slow;
static float lp1, lp2, hpl, e_low, e_all, e_hi, slow_low, pk_all = 0.05f, pk_hi = 0.02f;
static uint32_t kick_gap;
static uint8_t kick_armed = 1;
static volatile uint32_t kicks;
static volatile float lvl_all, lvl_hi;
static uint32_t kicks_seen;
static float kick_env;
#define WRING 128u
static float wring[WRING];
static volatile uint32_t wring_w;
static uint32_t wdec;

/* MIDI clock: its tempo drives the time (120 BPM = 1x) */
static uint32_t mclk_ticks, mclk_win_ticks, mclk_win_ms, mclk_last_ms;
static float mclk_bpm;                   /* 0: no clock */

/* ------------------------------------------------------------------ the overlay */
#define HUD_Y 206
#define HUD_H (PF_H - HUD_Y)
static char hud_a[24], hud_b[24];
static float hud_bar = -1.0f;
static uint32_t hud_until;
static int hud_shown, lat_hud;
static int spl_wait, spl_lat, spl_key;
static uint32_t spl_ms;
/* what the overlay shows: a message (hud_a/hud_b), the knob map of the page, or the legend (HOME held) */
enum { OV_MSG, OV_MAP, OV_LEGEND };
static int ov_mode, ov_lat;
static int map_act = -1, map_par = -1, map_fx, map_fx_lat; /* the knob column touched, the last turned parameter */
static uint32_t map_par_until, home_t0;
static int home_legend;
#define MAP_Y 186                        /* the knob map: 54 px at the bottom */
#define MSG_Y HUD_Y

static void map_show(int col, int par)
{
    map_act = col;
    if (par >= 0) { map_par = par; map_par_until = now_ms + 1800u; }
    ov_mode = OV_MAP;
    hud_until = now_ms + 2400u;
}

static void hud_show(const char *a, const char *b, float bar)
{
    ov_mode = OV_MSG;
    pl_strncpy(hud_a, a, sizeof hud_a);
    pl_strncpy(hud_b, b ? b : "", sizeof hud_b);
    hud_bar = bar;
    hud_until = now_ms + 1600u;
}

static void par_text(char *b, int n, int p)
{
    const pf_param_t *q = &pf_param[p];
    float v = now_s.p[p];
    if (q->kind == PK_E) {
        int x = (int)(v + 0.5f);
        const char *t = p == P_scan ? SCAN_NAME[x] : p == P_fg ? GEOM_NAME[x] : p == P_tube ? TUBE_NAME[x] :
                        p == P_mir ? (x ? "ON" : "OFF") : SHAPE_NAME[x];
        pl_strncpy(b, t, (size_t)n);
    } else if (q->kind == PK_I) g_fmt(b, n, "%d", (int)(v + 0.5f));
    else if (q->lo < 0.0f) g_fmt(b, n, "%d", (int)(v * 100.0f + (v < 0.0f ? -0.5f : 0.5f)));
    else g_fmt(b, n, "%d", (int)((v - q->lo) / (q->hi - q->lo) * 100.0f + 0.5f));
}

static void hud_par(int p)
{
    char a[24], b[16];
    const pf_param_t *q = &pf_param[p];
    const char *pg = page < 3 ? PAGES[page].name + 4 : page == 3 ? "MOD" : 0;   /* X, Y, Z, MOD before the name */
    if (pg && (p < P_scan)) g_fmt(a, sizeof a, "%s %s", pg, q->name);
    else pl_strncpy(a, q->name, sizeof a);
    par_text(b, sizeof b, p);
    hud_show(a, b, q->kind == PK_E ? -1.0f : (now_s.p[p] - q->lo) / (q->hi - q->lo));
}

/* ------------------------------------------------------------------ init */
void pf_app_init(float sample_rate)
{
    sr = sample_rate;
    scenes_load();
    now_s = scenes[0];
    target = now_s;
    pl_memcpy(vs.p, now_s.p, sizeof vs.p);
    a_low = 1.0f - pl_expf(-PL_TWO_PI * 150.0f / sr);
    a_high = 1.0f - pl_expf(-PL_TWO_PI * 3000.0f / sr);
    k_atk = 1.0f - pl_expf(-1.0f / (0.003f * sr));
    k_rel = 1.0f - pl_expf(-1.0f / (0.12f * sr));
    k_slow = 1.0f - pl_expf(-1.0f / (0.4f * sr));
    pf_synth_reset();
    g_noclip();
    g_clear(C_PAPER);
    spl_wait = 1;                                       /* the intro starts with the first frame (pf_splash.c) */
    hud_until = 2500u;
    pf_dirty_y0 = 0;
    pf_dirty_y1 = PF_H - 1;
}

/* ------------------------------------------------------------------ audio, and the waveform */
void pf_app_audio(float *l, float *r, int n)
{
    int i;
    float g = (float)master / 1023.0f;
    g *= g;
    for (i = 0; i < n; i++) {
        float m = 0.5f * (l[i] + r[i]), x, hi;
        lp1 += a_low * (m - lp1);
        lp2 += a_low * (lp1 - lp2);
        hpl += a_high * (m - hpl);
        hi = m - hpl;
        x = pl_absf(lp2);
        e_low += (x > e_low ? k_atk : k_rel) * (x - e_low);
        slow_low += k_slow * (e_low - slow_low);
        x = pl_absf(m);
        e_all += (x > e_all ? k_atk : k_rel) * (x - e_all);
        x = pl_absf(hi);
        e_hi += (x > e_hi ? k_atk : k_rel) * (x - e_hi);
        kick_gap++;
        if (!kick_armed) {
            if (e_low < slow_low * 1.15f + 0.002f) kick_armed = 1;
        } else if (e_low > slow_low * 1.6f + 0.004f && e_low > 0.01f && kick_gap > (uint32_t)(0.11f * sr)) {
            kick_gap = 0;
            kick_armed = 0;
            kicks = kicks + 1u;
        }
        if (++wdec >= 4u) { wdec = 0; wring[wring_w & (WRING - 1u)] = m; wring_w = wring_w + 1u; }
        l[i] *= g;
        r[i] *= g;
    }
    pk_all = pl_maxf(e_all, pk_all * (1.0f - (float)n / (5.0f * sr)));
    pk_hi = pl_maxf(e_hi, pk_hi * (1.0f - (float)n / (5.0f * sr)));
    if (pk_all < 0.02f) pk_all = 0.02f;
    if (pk_hi < 0.01f) pk_hi = 0.01f;
    lvl_all = e_all / pk_all;
    lvl_hi = e_hi / pk_hi;
}

/* ------------------------------------------------------------------ MIDI */
static void recall(int k);
static void set_par(int p, float v)
{
    const pf_param_t *q = &pf_param[p];
    v = pl_clampf(v, q->lo, q->hi);
    if (q->kind != PK_F) v = pl_floorf(v + 0.5f);
    now_s.p[p] = target.p[p] = v;
}

void pf_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
    if (st == 0xF8u) { mclk_ticks++; mclk_last_ms = now_ms | 1u; return; }
    if (st == 0xFAu || st == 0xFBu || st == 0xFCu) return;
    if ((st & 0xF0u) == 0x90u && d2) {                  /* notes 36..43: the scenes */
        if (d1 >= 36u && d1 < 36u + NSCENE) recall(d1 - 36);
        return;
    }
    if ((st & 0xF0u) == 0xB0u && d1 >= 20u && d1 < 20u + PF_NP) {   /* CC 20..70: the patch, in its order */
        const pf_param_t *q = &pf_param[d1 - 20];
        set_par(d1 - 20, q->lo + (q->hi - q->lo) * (float)d2 / 127.0f);
    }
}

static void clock_track(uint32_t ms)
{
    if (mclk_last_ms && ms - mclk_last_ms > 500u) { mclk_bpm = 0.0f; mclk_last_ms = 0; mclk_win_ticks = mclk_ticks; mclk_win_ms = ms; }
    if (ms - mclk_win_ms >= 500u) {
        uint32_t t = mclk_ticks - mclk_win_ticks;
        if (t >= 4u) {
            float bpm = pl_u2f(t) * 60000.0f / (24.0f * pl_u2f(ms - mclk_win_ms));
            mclk_bpm = mclk_bpm > 0.0f ? mclk_bpm + 0.5f * (bpm - mclk_bpm) : bpm;
        }
        mclk_win_ticks = mclk_ticks;
        mclk_win_ms = ms;
    }
}


/* ------------------------------------------------------------------ scenes: recall, dice */
static void glide_to(const scene_t *sc)
{
    int i;
    target = *sc;
    for (i = 0; i < PF_NP; i++)                         /* choices and whole numbers at once, the rest glides */
        if (pf_param[i].kind != PK_F || i == P_speed) now_s.p[i] = target.p[i];
    gliding = 1;
}

static void recall(int k)
{
    glide_to(&scenes[k]);
    scene_cur = k;
    hud_show(scene_name(k), "", -1.0f);
}

static float rnd(float lo, float hi) { return lo + (hi - lo) * pl_rng_unit(&rng); }
static int rndi(int lo, int hi) { return pl_rng_range(&rng, lo, hi); }
static int coin(float p) { return pl_rng_unit(&rng) < p; }

/* the dice (docs/beam.html's dice): a new patch with taste; TUBE's REACT and the SPEED stay */
static void dice(void)
{
    static const uint8_t RAT[] = {1, 2, 3, 4, 5, 6, 7};
    scene_t s;
    float *p = s.p;
    int sc;
    scene_defaults(&s);
    sc = coin(0.45f) ? SC_VECTOR : rndi(1, 3);
    p[P_scan] = (float)sc;
    p[P_xs] = (float)(coin(0.6f) ? SH_SIN : rndi(0, 3));
    p[P_ys] = (float)(coin(0.6f) ? SH_SIN : rndi(0, 3));
    p[P_xr] = RAT[rndi(0, 6)];
    p[P_yr] = RAT[rndi(0, 6)];
    p[P_xd] = rnd(-0.2f, 0.2f);
    p[P_yd] = rnd(-0.2f, 0.2f);
    p[P_xf] = coin(0.3f) ? rnd(0.0f, 0.5f) : 0.0f;
    p[P_yf] = coin(0.2f) ? rnd(0.0f, 0.4f) : 0.0f;
    p[P_xa] = rnd(0.3f, 0.9f);
    p[P_ya] = rnd(0.3f, 0.9f);
    p[P_zs] = (float)rndi(0, 3);
    p[P_zr] = (float)rndi(2, 60);
    p[P_zg] = coin(0.3f) ? rnd(0.3f, 0.9f) : 0.0f;
    p[P_zw] = rnd(0.25f, 0.75f);
    p[P_ms] = (float)rndi(0, 3);
    p[P_mr] = (float)rndi(1, 5);
    p[P_ma] = coin(0.5f) ? rnd(0.0f, 0.6f) : 0.0f;
    p[P_lines] = (float)rndi(8, 48);
    p[P_disp] = sc ? rnd(0.15f, 0.7f) : (coin(0.4f) ? rnd(0.0f, 0.4f) : 0.0f);
    p[P_zmod] = sc ? rnd(0.2f, 0.9f) : 0.0f;
    p[P_fg] = (float)rndi(0, 3);
    p[P_ff] = rnd(0.2f, 0.7f);
    p[P_fs] = rnd(-0.5f, 0.5f);
    p[P_fw] = rnd(0.0f, 0.5f);
    p[P_sym] = coin(0.35f) ? (float)rndi(2, 6) : 1.0f;
    p[P_mir] = coin(0.25f) ? 1.0f : 0.0f;
    p[P_echo] = coin(0.25f) ? (float)rndi(1, 3) : 0.0f;
    p[P_tilt] = sc ? rnd(0.0f, 0.6f) : 0.0f;
    p[P_rx] = coin(0.5f) ? rnd(-0.25f, 0.25f) : 0.0f;
    p[P_ry] = coin(0.5f) ? rnd(-0.25f, 0.25f) : 0.0f;
    p[P_size] = rnd(0.6f, 1.05f);
    p[P_fbm] = coin(0.35f) ? rnd(0.4f, 0.85f) : 0.0f;
    p[P_fbz] = rnd(-0.5f, 0.6f);
    p[P_fbr] = rnd(-0.5f, 0.5f);
    p[P_tube] = (float)rndi(0, 3);
    p[P_persist] = rnd(0.25f, 0.6f);
    p[P_focus] = rnd(0.15f, 0.45f);
    /* restraint: what crowds the screen gets less gain (busy scenes were the ones that went white) */
    {
        float busy = (float)(int)p[P_sym] * (p[P_mir] > 0.5f ? 2.0f : 1.0f) * (1.0f + p[P_echo]) + p[P_fbm] * 3.0f +
                     (sc ? p[P_lines] / 16.0f : 0.0f);
        p[P_gain] = pl_clampf(0.6f - 0.04f * busy + rnd(-0.08f, 0.08f), 0.2f, 0.6f);
    }
    p[P_speed] = now_s.p[P_speed];
    p[P_react] = now_s.p[P_react];
    target = s;
    {
        int i;
        for (i = 0; i < PF_NP; i++)
            if (pf_param[i].kind != PK_F) now_s.p[i] = target.p[i];
    }
    gliding = 1;
    hud_show("DICE", "", -1.0f);
}

/* ------------------------------------------------------------------ the knobs -> the engine's state */
static float twave;                      /* (the stand-in waveform without an input) */
static void make_state(float dt)
{
    float clk = mclk_bpm > 0.0f ? mclk_bpm / 120.0f : 1.0f;
    float t = dt * (0.25f + now_s.p[P_speed] * 1.5f) * clk;
    float hold, blk;
    int i;
    if (!running) t = 0.0f;
    tt += t;
    if (tt >= 16.0f * 16000.0f) tt -= 16.0f * 16000.0f;
    pl_memcpy(vs.p, now_s.p, sizeof vs.p);
    vs.tt_hi = pl_floorf(tt / 16.0f);
    vs.tt_lo = tt - vs.tt_hi * 16.0f;
    vs.lv = pl_clampf(lvl_all, 0.0f, 2.0f);
    vs.hi = pl_clampf(lvl_hi, 0.0f, 2.0f);
    vs.kick = kick_env;
    /* the waveform: the last 128 (every 4th) samples, as 32, scaled to the input's peak */
    if (plat_input_state() != 0 || pk_all > 0.021f) {
        uint32_t w = wring_w;
        float k = 0.8f / pk_all;
        for (i = 0; i < PF_NWAVE; i++) {
            uint32_t j = w - WRING + (uint32_t)i * 4u;
            vs.wave[i] = pl_clampf(wring[j & (WRING - 1u)] * k, -1.0f, 1.0f);
        }
    } else {                             /* no input: a slow, living stand-in */
        twave += dt;
        for (i = 0; i < PF_NWAVE; i++) {
            float x = (float)i / (float)PF_NWAVE;
            vs.wave[i] = 0.7f * pl_fsin01(x) + 0.25f * pl_fsin01(pl_wrap01(3.0f * x + twave * 0.21f));
        }
    }
    /* the performance keys */
    {
        float e;
        int beat = 0;
        /* a beat: a kick from the input, else a quarter of the MIDI clock, else every 0.5 s */
        if (kicks != beat_kicks) { beat_kicks = kicks; beat = 1; beat_ms = now_ms; }
        else if (mclk_bpm > 0.0f) {
            uint32_t q = mclk_ticks / 24u;
            if (q != beat_qtr) { beat_qtr = q; beat = 1; }
        } else if (now_ms - beat_ms > 1500u && (now_ms / 500u) != ((now_ms - (uint32_t)(dt * 1000.0f)) / 500u)) beat = 1;
        /* SLAM: a hit on the press and on every beat while held; size, light and the feedback jump, then ~0.3 s */
        if ((perf & (1u << K_SLAM)) && beat) slam_e = 1.0f;
        slam_e *= pl_expf(-dt * 9.0f);
        if (slam_e > 0.01f) {
            e = slam_e;
            vs.p[P_size] = pl_clampf(vs.p[P_size] * (1.0f + 0.4f * e), 0.2f, 1.3f);
            vs.p[P_gain] = pl_clampf(vs.p[P_gain] + 0.45f * e, 0.0f, 1.0f);
            vs.p[P_focus] = pl_clampf(vs.p[P_focus] + 0.35f * e, 0.0f, 1.0f);
            vs.p[P_fbm] = pl_maxf(vs.p[P_fbm], 0.75f * e);
            vs.p[P_fbz] = pl_clampf(vs.p[P_fbz] + 1.2f * e, -1.0f, 1.0f);
            vs.kick = pl_maxf(vs.kick, e);
            vs.p[P_react] = pl_maxf(vs.p[P_react], e);
        }
        /* WARP: feedback zoom and spin speed up while held (~2 s to full); let go and it snaps back */
        if (perf & (1u << K_WARP)) warp_e = pl_minf(1.0f, warp_e + dt * 0.5f);
        else warp_e = 0.0f;
        if (warp_e > 0.0f) {
            e = warp_e * (2.0f - warp_e);
            vs.p[P_fbm] = pl_maxf(vs.p[P_fbm], 0.55f + 0.4f * e);
            vs.p[P_fbz] = pl_clampf(vs.p[P_fbz] + (1.0f - vs.p[P_fbz]) * e, -1.0f, 1.0f);
            vs.p[P_fbr] = pl_clampf(vs.p[P_fbr] + 0.8f * e * (vs.p[P_fbr] < 0.0f ? -1.0f : 1.0f), -1.0f, 1.0f);
            vs.p[P_persist] = pl_maxf(vs.p[P_persist], 0.5f + 0.3f * e);
        }
        /* SCRAMBLE: new X/Y ratios on the press and on every beat (pairs that make closed figures) */
        if (perf & (1u << K_SCRAMBLE)) {
            static const uint8_t PAIR[12][2] = {{3, 2}, {5, 4}, {4, 3}, {5, 2}, {7, 4}, {5, 3}, {7, 5}, {8, 5},
                                                {9, 7}, {7, 2}, {9, 4}, {6, 5}};
            if (beat || (perf_new & (1u << K_SCRAMBLE))) {
                int k = (int)(pl_rng_next(&rng) % 12u), sw = (int)(pl_rng_next(&rng) & 1u);
                scr_x = PAIR[k][sw];
                scr_y = PAIR[k][!sw];
            }
            vs.p[P_xr] = (float)scr_x;
            vs.p[P_yr] = (float)scr_y;
        }
        /* TEAR: lost sync. A new glitch every 60-200 ms: the frame jumps sideways, tilts, bends; the yoke rings */
        if (perf & (1u << K_TEAR)) {
            tear_ms -= dt * 1000.0f;
            if (tear_ms <= 0.0f) {
                tear_ms = 60.0f + (float)(pl_rng_next(&rng) % 140u);
                tear_tilt = ((float)(pl_rng_next(&rng) % 200u) - 100.0f) * 0.009f;
                tear_shx = (pl_rng_next(&rng) & 1u) ? 1.0f : -1.0f;
                tear_bend = 0.4f + (float)(pl_rng_next(&rng) % 100u) * 0.006f;
            }
            vs.p[P_yoke] = 1.0f;
            vs.p[P_sag] = 1.0f;
            vs.p[P_tilt] = pl_clampf(vs.p[P_tilt] + tear_tilt, -1.0f, 1.0f);
            vs.p[P_disp] = pl_clampf(vs.p[P_disp] + tear_bend, 0.0f, 1.0f);
            vs.p[P_fbm] = pl_maxf(vs.p[P_fbm], 0.85f);
            vs.p[P_xf] = pl_clampf(vs.p[P_xf] + tear_bend * 0.8f, 0.0f, 1.0f);   /* the line wobbles sideways */
            vs.p[P_size] = pl_clampf(vs.p[P_size] * (1.0f + 0.15f * tear_tilt), 0.2f, 1.3f);
            vs.p[P_fbx] = tear_shx;
            vs.p[P_fby] = tear_shx * -0.3f;
            vs.p[P_xd] = pl_clampf(vs.p[P_xd] + tear_shx * 0.5f, -1.0f, 1.0f);
            vs.dg = 0.5f;                                   /* the colours slip as the sync goes */
        } else tear_ms = 0.0f;
        /* STROBE: a glaring flash on every beat (eighths with a clock), the beam off between them */
        {   /* (eighths of the clock; with neither clock nor kicks, every 0.25 s) */
            int free_run = mclk_bpm <= 0.0f && now_ms - beat_ms > 1500u;
            int tick = free_run ? (now_ms / 250u) != strobe_free : 0;
            strobe_free = now_ms / 250u;
            if ((perf & (1u << K_STROBE)) && ((beat && !free_run) || tick || (perf_new & (1u << K_STROBE)) ||
                                              (mclk_bpm > 0.0f && (mclk_ticks / 12u) != strobe_8th))) strobe_e = 1.0f;
        }
        strobe_8th = mclk_ticks / 12u;
        strobe_e *= pl_expf(-dt * 14.0f);
        if (perf & (1u << K_STROBE)) {
            vs.p[P_persist] = pl_minf(vs.p[P_persist], 0.2f);   /* short afterglow: dark gaps between flashes */
            vs.p[P_gain] = pl_clampf(vs.p[P_gain] + 0.6f * strobe_e, 0.0f, 1.0f);
            vs.p[P_focus] = pl_clampf(vs.p[P_focus] + 0.5f * strobe_e, 0.0f, 1.0f);
            vs.p[P_size] = pl_clampf(vs.p[P_size] * (1.0f + 0.12f * strobe_e), 0.2f, 1.3f);
        }
    }
    hold = (perf & (1u << K_STROBE)) && strobe_e < 0.2f ? 1.0f : 0.0f;
    blk = (perf & (1u << K_BLACK)) || hold > 0.0f;
    perf_new = 0;
    dg_s += dt;
    if (!(perf & (1u << K_TEAR))) vs.dg = dg_s < 3.0f ? 1.6f * pl_expf(-dg_s * 1.6f) : 0.0f;
    vs.inv = (perf & (1u << K_INVERT)) != 0u;
    if ((perf & (1u << K_STROBE)) && strobe_e > 0.6f) vs.inv = !vs.inv;   /* the flash: the whole glass lights up */
    vs.blk = (uint8_t)(blk ? 1 : 0);
    vs.clr = (uint8_t)(first || (perf & (1u << K_BLACK)) != 0u);   /* (blackout: the screen dark at once) */
    first = 0;
}

const struct pf_vs *pf_app_state(uint32_t *frame)
{
    if (frame) *frame = frame_no;
    return &vs;
}

/* ------------------------------------------------------------------ the frame */
static void leds(void)
{
    int i, st = plat_input_state();
    for (i = 0; i < NLEDS; i++) pf_leds[i] = LED_OFF;
    for (i = 0; i < NSCENE; i++) pf_leds[NBTN + WK[i]] = i == scene_cur ? LED_ON : LED_GLOW;
    for (i = 0; i < NPERF; i++) pf_leds[NBTN + WK[8 + i]] = (perf >> i) & 1u ? LED_ON : LED_OFF;
    for (i = 0; i < NPAGE; i++) pf_leds[NBTN + BK[i]] = i == page ? LED_ON : LED_GLOW;
    pf_leds[B_PLAY] = running ? (mclk_bpm > 0.0f ? LED_MID : LED_ON) : LED_BREATH;
    pf_leds[B_ARP] = st == 2 ? LED_ON : st == 1 ? LED_BREATH : LED_OFF;
    pf_leds[B_GLO] = hud_on ? LED_ON : LED_GLOW;
    pf_leds[B_FX] = PAGES[page].knob[4] != NO ? LED_MID : LED_OFF;
    pf_leds[B_SAVE] = LED_GLOW;
    pf_leds[B_REC] = LED_GLOW;
    pf_leds[B_OCTDN] = pf_leds[B_OCTUP] = LED_GLOW;
}

static void turn_quiet(int p, int c)
{
    const pf_param_t *q = &pf_param[p];
    float step = q->kind == PK_F ? (q->hi - q->lo) / 100.0f : 1.0f;
    if (q->kind == PK_E) {               /* choices wrap round */
        int n = (int)(q->hi - q->lo) + 1, v = ((int)(now_s.p[p] + 0.5f) + (c > 0 ? 1 : -1) + n) % n;
        now_s.p[p] = target.p[p] = (float)v;
    } else set_par(p, now_s.p[p] + (float)c * step);
}

static void turn_at(int p, int c, int col)
{
    turn_quiet(p, c);
    map_show(col, p);
}

static void turn(int p, int c)
{
    const pf_param_t *q = &pf_param[p];
    float step = q->kind == PK_F ? (q->hi - q->lo) / 100.0f : 1.0f;
    if (q->kind == PK_E) {               /* choices wrap round */
        int n = (int)(q->hi - q->lo) + 1, v = ((int)(now_s.p[p] + 0.5f) + (c > 0 ? 1 : -1) + n) % n;
        now_s.p[p] = target.p[p] = (float)v;
    } else set_par(p, now_s.p[p] + (float)c * step);
    hud_par(p);
}

int pf_app_frame(const pf_input_t *in, uint32_t ms)
{
    uint32_t down = in->keys & ~prev_keys, bdown = in->buttons & ~prev_buttons, i, k;
    float dt = pl_u2f(ms - last_ms) * 0.001f;
    int fx = (in->buttons >> B_FX) & 1u, save = (in->buttons >> B_SAVE) & 1u, st0 = plat_input_state();
    static int st_prev;
    static uint32_t prev_fx;
    if (dt > 0.1f) dt = 0.1f;
    last_ms = ms;
    now_ms = ms;
    master = in->master;
    prev_keys = in->keys;
    prev_buttons = in->buttons;
    {   /* logical frames follow the clock (16 ms each), however often the FM-1 manages to call */
        uint32_t f = ms / 16u;
        frame_no = f > frame_no ? f : frame_no + 1u;
    }
    clock_track(ms);
    if (spl_wait) { spl_wait = 0; pf_splash_start(ms); }
    if (pf_splash_active()) {                           /* the intro: a key skips it; drawn at pf_frame_begin */
        spl_ms = ms;
        if (down | bdown) spl_key = 1;
        pf_splash_leds(pf_leds, NBTN, WK);
        pf_dirty_y0 = 0;
        pf_dirty_y1 = PF_H - 1;
        return 1;
    }
    /* white keys: 1..8 the scenes (SAVE held: store), 9..16 the performance keys */
    for (i = 0; i < 16u; i++) {
        uint32_t bit = 1u << WK[i];
        if (i < NSCENE) {
            if (!(down & bit)) continue;
            if (save) {
                scene_t keep = scenes[i];
                uint8_t was = rec.mine[i];
                int rc;
                scenes[i] = now_s;
                rec.mine[i] = 1;
                rc = scenes_save();
                if (rc) { scenes[i] = keep; rec.mine[i] = was; }   /* not in the flash: not stored at all */
                else scene_cur = (int)i;
                hud_show(save_text(rc), rc ? "" : scene_name((int)i), -1.0f);
            } else recall((int)i);
        } else {
            uint32_t b = 1u << (i - 8u);
            if (in->keys & bit) {
                if (!(perf & b)) {
                    hud_show(PERF_NAME[i - 8u], "", -1.0f);
                    if (i - 8u == K_DEGAUSS) dg_s = 0.0f;   /* the coil fires on the press */
                    if (i - 8u == K_SLAM) slam_e = 1.0f;
                    perf_new |= b;
                }
                perf |= b;
            } else perf &= ~b;
        }
    }
    /* black keys 1..8: the pages */
    for (i = 0; i < NPAGE; i++)
        if (down & (1u << BK[i])) { page = (int)i; map_show(-1, -1); }

    /* buttons */
    if (bdown & (1u << B_OCTDN)) { page = (page + NPAGE - 1) % NPAGE; map_show(-1, -1); }
    if (bdown & (1u << B_OCTUP)) { page = (page + 1) % NPAGE; map_show(-1, -1); }
    if (bdown & (1u << B_PLAY)) { running = !running; hud_show(running ? "RUN" : "HOLD", "", -1.0f); }
    if (bdown & (1u << B_REC)) dice();
    if (bdown & (1u << B_GLO)) hud_on = !hud_on;
    if (bdown & (1u << B_ARP)) plat_input_select(st0 == 0);
    if ((bdown & (1u << B_HOME)) && save) {    /* SAVE + HOME twice: the factory scenes back (all eight) */
        if (factory_ask && ms - factory_ask < 3000u) {
            int rc;
            pl_memset(&rec, 0, sizeof rec);
            for (k = 0; k < NSCENE; k++) scene_factory(&scenes[k], (int)k);
            rc = scenes_save();
            factory_ask = 0;
            hud_show(rc ? save_text(rc) : "FACTORY SCENES", "", -1.0f);
        } else {
            factory_ask = ms | 1u;
            hud_show("FACTORY SCENES?", "SAVE+HOME AGAIN", -1.0f);
        }
    } else if (bdown & (1u << B_HOME)) home_t0 = ms | 1u;
    if (home_t0 && (in->buttons >> B_HOME) & 1u) {
        if (ms - home_t0 > 350u) home_legend = 1;  /* held: the legend, as long as HOME is down */
    } else if (home_t0) {                            /* let go: a tap shows the drawing time */
        if (!home_legend && !save) {
            char b[24];
            int dm, ap;
            plat_stats(&dm, &ap);
            g_fmt(b, sizeof b, "%d MS  AUDIO %d%%", dm, ap);
            hud_show("DRAW", b, -1.0f);
        }
        home_t0 = 0;
        home_legend = 0;
    }
    if (st0 != st_prev) {
        hud_show(st0 == 0 ? "INPUT: COMPUTER" : st0 == 1 ? "INPUT: INTERFACE" : "INTERFACE OK",
                 st0 == 1 ? "LOOKING" : "", -1.0f);
        st_prev = st0;
    }

    /* encoders: K1..K4 the page's knobs (FX held: the second four), SELECT the speed, ALGORITHM / PRESETS the
     * page's choices. A turned knob stops the glide for that knob only. */
    for (k = E_K1; k <= E_K4; k++) {
        int c = in->enc[k], p = PAGES[page].knob[(int)(k - E_K1) + (fx ? 4 : 0)];
        if (c && p != NO) turn_at(p, c, (int)(k - E_K1));
    }
    if ((uint32_t)fx != prev_fx && PAGES[page].knob[4] != NO) map_show(-1, -1);   /* FX: the second four */
    if (fx && ov_mode == OV_MAP && PAGES[page].knob[4] != NO) hud_until = ms + 1200u;   /* stays while FX is held */
    prev_fx = (uint32_t)fx;
    map_fx = fx;
    if (in->enc[E_SELECT]) turn(P_speed, in->enc[E_SELECT]);
    if (in->enc[E_ALGO] && PAGES[page].algo != NO) turn_at(PAGES[page].algo, in->enc[E_ALGO], 4);
    if (in->enc[E_PRESETS] && PAGES[page].presets != NO) turn_at(PAGES[page].presets, in->enc[E_PRESETS], 5);

    /* the glide to a recalled scene: ~0.5 s (numbers only; choices jumped) */
    if (gliding) {
        float diff = 0.0f;
        int p;
        for (p = 0; p < PF_NP; p++) {
            float a = now_s.p[p], b = target.p[p];
            if (pf_param[p].kind != PK_F) { now_s.p[p] = b; continue; }
            now_s.p[p] = a + 0.12f * (b - a);
            diff += pl_absf(b - a);
        }
        if (diff < 0.002f) { now_s = target; gliding = 0; }
    }

    /* the input's kicks */
    k = kicks;
    if (k != kicks_seen) { kicks_seen = k; kick_env = 1.0f; }
    else { kick_env *= 0.85f; if (kick_env < 0.02f) kick_env = 0.0f; }

    make_state(dt);
    hud_shown = home_legend || (hud_on && (int32_t)(hud_until - ms) > 0);
    leds();
    pf_dirty_y0 = 0;
    pf_dirty_y1 = PF_H - 1;
    return 1;
}

/* ------------------------------------------------------------------ the knob map and the legend
 * One rule for the whole overlay: white text on the picture dimmed to a quarter; a control's name in small block
 * capitals, in an outline when it can be used, filled while it is being touched. The four columns stand where
 * K1..K4 stand. */
static const char *map_label(int p)     /* the column's label (at most 54 px); the full name shows on a turn */
{
    if (p == P_sym) return "SYM";
    if (p == P_edel) return "DELAY";
    if (p == P_fbm) return "MIX";
    if (p == P_echo) return "ECHO";
    return pf_param[p].name;
}

static int chip_w(const char *s) { return g_text_w(s) + 8; }
static int chip(const char *s, int x, int y, int filled)   /* a control's name (text at y); returns its width */
{
    int w = chip_w(s);
    if (filled) { g_fill(x, y - 1, w, 17, C_INK); g_text(s, x + 4, y, C_PAPER); }
    else { g_rect(x, y - 1, w, 17, C_INK); g_text(s, x + 4, y, C_INK); }
    return w;
}

static void item(const char *s, int x, int y, int on)    /* a legend line; the current one filled */
{
    if (on) { g_fill(x - 3, y - 1, g_text_w(s) + 6, 15, C_INK); g_text(s, x, y, C_PAPER); }
    else g_text(s, x, y, C_INK);
}

static void heading(const char *a, const char *b, int y)
{
    int x;
    g_text(a, 8, y, C_INK);
    g_text_r(b, PF_W - 8, y, C_INK);
    for (x = 8; x < PF_W - 8; x += 2) g_pixel(x, y + 16, C_INK);
}

static void value_bar(int p, int x, int y, int w)
{
    const pf_param_t *q = &pf_param[p];
    float v = now_s.p[p], t = pl_clampf((v - q->lo) / (q->hi - q->lo), 0.0f, 1.0f);
    int n = (int)(q->hi - q->lo) + 1, i;
    if (q->kind == PK_I && n <= 9) {                   /* few steps: one cell each */
        int cw = (w + 2) / n, k = (int)(v - q->lo + 0.5f);
        for (i = 0; i < n; i++) {
            if (i <= k) g_fill(x + i * cw, y, cw - 2, 3, C_INK);
            else g_pixel(x + i * cw + (cw - 2) / 2, y + 1, C_INK);
        }
        return;
    }
    for (i = 0; i < w; i += 2) g_pixel(x + i, y + 1, C_INK);   /* the track: a dotted hairline */
    if (q->lo < 0.0f) {                                /* bipolar: from the middle */
        int m = x + w / 2, e = x + (int)(t * (float)w + 0.5f);
        g_fill(e < m ? e : m, y, e < m ? m - e : e - m, 3, C_INK);
        g_fill(m, y - 2, 1, 7, C_INK);
    } else g_fill(x, y, (int)(t * (float)w + 0.5f), 3, C_INK);
}

static void draw_map(void)
{
    const page_t *pg = &PAGES[page];
    int y = MAP_Y, x, c, two = pg->knob[4] != NO, fx = two && map_fx_lat, xr = PF_W - 8;
    int turned = map_par >= 0 && (int32_t)(map_par_until - now_ms) > 0;
    char v[24];
    g_fill(0, y, PF_W, PF_H - y, C_PAPER);
    /* the head: the page, FX when it has a second four; on the right what was just turned, else ALGO / PRE */
    x = 8 + g_text(pg->name, 8, y + 6, C_INK) + 6;
    if (two) x += chip("FX", x, y + 6, fx) + 6;
    if (turned && map_par != pg->algo && map_par != pg->presets) {
        par_text(v, sizeof v, map_par);
        if (map_par == P_mir) pl_strncpy(v, now_s.p[P_mir] > 0.5f ? "MIRROR" : "NO MIRROR", sizeof v);
        g_text_r(v, xr, y + 6, C_INK);
        xr -= g_text_w(v) + 6;
        if (pf_param[map_par].kind != PK_E) g_text_r(pf_param[map_par].name, xr, y + 6, C_INK);
    } else {
        static const char *const TAG[2] = {"ALGO", "PRE"};
        char t[2][24];
        int k, need = 0, quiet = -1;
        for (k = 0; k < 2; k++) {                       /* both, if they fit; else PRE's value only once turned */
            int p = k ? pg->presets : pg->algo;
            t[k][0] = 0;
            if (p == NO) continue;
            par_text(t[k], sizeof t[k], p);
            if (p == P_mir) pl_strncpy(t[k], now_s.p[P_mir] > 0.5f ? "MIRROR" : "NO MIRROR", sizeof t[k]);
            need += chip_w(TAG[k]) + 4 + g_text_w(t[k]) + 10;
        }
        if (need > xr - x && pg->presets != NO && !(map_act == 5 && turned)) quiet = 1;
        else if (need > xr - x) quiet = 0;
        for (k = 1; k >= 0; k--) {
            int p = k ? pg->presets : pg->algo;
            if (p == NO) continue;
            if (k != quiet) {
                g_text_r(t[k], xr, y + 6, C_INK);
                xr -= g_text_w(t[k]) + 4;
            }
            xr -= chip_w(TAG[k]);
            chip(TAG[k], xr, y + 6, map_act == 4 + k && turned);
            xr -= 10;
        }
    }
    /* the four knobs */
    for (c = 0; c < 4; c++) {
        int p = pg->knob[c + (fx ? 4 : 0)], cx = c * 60 + 3;
        if (p == NO) { int i; for (i = 0; i < 54; i += 4) g_pixel(cx + i, y + 46, C_INK); continue; }
        if (c == map_act) {
            g_fill(cx - 2, y + 24, g_text_w(map_label(p)) + 4, 16, C_INK);
            g_text(map_label(p), cx, y + 25, C_PAPER);
        } else g_text(map_label(p), cx, y + 25, C_INK);
        value_bar(p, cx, y + 45, 54);
    }
}

static void draw_legend(void)                    /* HOME held: what every key does, the current ones filled */
{
    char n[24];
    int i;
    g_fill(0, 0, PF_W, PF_H, C_PAPER);
    heading("PAGES", "BLACK KEYS", 2);
    for (i = 0; i < NPAGE; i++) {
        g_fmt(n, sizeof n, "%d  %s", i + 1, PAGES[i].name);
        item(n, 8 + (i / 4) * 116, 21 + (i % 4) * 14, i == page);
    }
    heading("SCENES", "WHITE 1-8", 82);
    for (i = 0; i < NSCENE; i++) {
        g_fmt(n, sizeof n, "%d  %s", i + 1, scene_name(i));
        item(n, 8 + (i / 4) * 116, 101 + (i % 4) * 14, i == scene_cur);
    }
    heading("HOLD", "WHITE 9-16", 162);
    for (i = 0; i < NPERF; i++) {
        g_fmt(n, sizeof n, "%d  %s", i + 9, PERF_NAME[i]);
        item(n, 8 + (i / 4) * 116, 181 + (i % 4) * 14, (int)((perf >> i) & 1u));
    }
}

/* ------------------------------------------------------------------ drawing */
void pf_frame_begin(void)
{
    int n;
    spl_lat = 0;
    if (pf_splash_active()) {
        spl_lat = pf_splash_update(spl_ms, spl_key);
        spl_key = 0;
        if (spl_lat) { rendered_frame = frame_no; return; }
        rendered_frame = frame_no - 1u;                 /* over: the synth goes on from here */
    }
    n = (int)(frame_no - rendered_frame);
    rendered_frame = frame_no;
    pf_synth_begin(&vs, n);
    vs.clr = 0;
}

int pf_frame_work(int rows) { return spl_lat ? 1 : pf_synth_work(rows); }

void pf_frame_show(void)
{
    if (spl_lat) { lat_hud = 0; return; }
    pf_synth_show();
    lat_hud = hud_shown;
    ov_lat = home_legend ? OV_LEGEND : ov_mode;
    map_fx_lat = map_fx;
    if (!lat_hud) return;
    g_noclip();
    if (ov_lat == OV_LEGEND) draw_legend();
    else if (ov_lat == OV_MAP) draw_map();
    else {                                              /* a message: name, value, a hairline bar */
        g_fill(0, MSG_Y, PF_W, PF_H - MSG_Y, C_PAPER);
        g_text(hud_a, 8, MSG_Y + 6, C_INK);
        if (hud_b[0]) g_text_r(hud_b, PF_W - 8, MSG_Y + 6, C_INK);
        if (hud_bar >= 0.0f) {
            int w = (int)(pl_clampf(hud_bar, 0.0f, 1.0f) * (float)(PF_W - 16) + 0.5f), x;
            for (x = 8; x < PF_W - 8; x += 2) g_pixel(x, MSG_Y + 26, C_INK);
            g_fill(8, MSG_Y + 25, w, 3, C_INK);
        }
    }
}

void pf_render_rows(uint16_t *out, int y0, int n)
{
    int y, x;
    if (spl_lat) { pf_splash_rows(out, y0, n); return; }
    int top = ov_lat == OV_LEGEND ? 0 : ov_lat == OV_MAP ? MAP_Y : MSG_Y;
    pf_synth_rows(out, y0, n, PF_W);
    if (!lat_hud || y0 + n <= top) return;
    for (y = y0 < top ? top : y0; y < y0 + n; y++) {   /* the overlay: the picture dimmed to a quarter, text white */
        uint16_t *o = out + (y - y0) * PF_W;
        const uint8_t *fb = &g_fb[y * GSTRIDE];
        for (x = 0; x < PF_W; x++)
            o[x] = (fb[x >> 3] & (0x80u >> (x & 7))) ? 0xFFFFu : (uint16_t)((o[x] >> 2) & 0x39E7u);
    }
}

uint32_t pf_app_frames(void) { return frame_no; }      /* (the host simulator's tests) */
int pf_app_scene(void) { return scene_cur; }
