/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the app. The controls (six pages of knobs: OSC A, OSC B, OSC C, COLOUR, FEEDBACK, SPACE), eight
 * scenes, the performance keys, the clock (free, or the tempo of MIDI clock), the audio analysis (kick, level,
 * highs) that moves the picture, the overlay and the LEDs. Each frame it turns the knobs into the synth state
 * (pf_synth.h), which the FM-1 renders and the HD viewer receives. */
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

/* ------------------------------------------------------------------ pages and parameters */
enum { PG_A, PG_B, PG_C, PG_COL, PG_FB, PG_SPACE, NPAGE };
static const char *const PAGE_NAME[NPAGE] = {"OSC A", "OSC B", "OSC C", "COLOUR", "FEEDBACK", "SPACE"};

enum { U_PCT, U_BIP, U_FREQ, U_DEG, U_INT, U_X };
typedef struct { const char *name; uint8_t page, slot, unit; float lo, hi, def, click; } par_t;

/* per oscillator: 7 parameters, in the order of OSC_PARS */
enum { O_FREQ, O_ANGLE, O_SPEED, O_MOD, O_LEVEL, O_SPIN, O_WIDTH, NOP };
#define OP(o, k) ((o) * NOP + (k))
enum {
    P_HUE = 3 * NOP, P_SPREAD, P_SAT, P_CONTRAST, P_DRIFT, P_BRIGHT,
    P_AMOUNT, P_ZOOM, P_ROTATE, P_KEY, P_SHIFTX, P_SHIFTY, P_FBHUE,
    P_SCALE, P_WARP, P_WSPEED, P_SCAN, P_REACT,
    P_RATE, NPAR
};
static par_t PAR[NPAR];
static const par_t OSC_PARS[NOP] = {
    {"FREQ", 0, 0, U_FREQ, 0.0f, 1.0f, 0.4f, 0.005f},
    {"ANGLE", 0, 1, U_DEG, 0.0f, 1.0f, 0.0f, 1.0f / 144.0f},
    {"SPEED", 0, 2, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"MOD", 0, 3, U_PCT, 0.0f, 1.0f, 0.0f, 0.01f},
    {"LEVEL", 0, 4, U_PCT, 0.0f, 1.0f, 0.0f, 0.01f},
    {"SPIN", 0, 5, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"WIDTH", 0, 6, U_PCT, 0.02f, 0.98f, 0.5f, 0.01f},
};
static const par_t REST_PARS[NPAR - 3 * NOP] = {
    {"HUE", PG_COL, 0, U_DEG, 0.0f, 1.0f, 0.55f, 1.0f / 144.0f},
    {"SPREAD", PG_COL, 1, U_PCT, 0.0f, 3.0f, 0.8f, 0.02f},
    {"SATURATION", PG_COL, 2, U_PCT, 0.0f, 1.0f, 0.8f, 0.01f},
    {"CONTRAST", PG_COL, 3, U_PCT, 0.0f, 4.0f, 1.0f, 0.02f},
    {"HUE DRIFT", PG_COL, 4, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"BRIGHTNESS", PG_COL, 5, U_PCT, 0.0f, 2.0f, 1.0f, 0.02f},
    {"AMOUNT", PG_FB, 0, U_PCT, 0.0f, 1.0f, 0.0f, 0.01f},
    {"ZOOM", PG_FB, 1, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"ROTATE", PG_FB, 2, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"KEY", PG_FB, 3, U_PCT, 0.0f, 1.0f, 0.0f, 0.01f},
    {"SHIFT X", PG_FB, 4, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"SHIFT Y", PG_FB, 5, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"FB HUE", PG_FB, 6, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"SCALE", PG_SPACE, 0, U_BIP, -1.0f, 1.0f, 0.0f, 0.01f},
    {"WARP", PG_SPACE, 1, U_PCT, 0.0f, 1.0f, 0.0f, 0.01f},
    {"WARP SPEED", PG_SPACE, 2, U_BIP, -1.0f, 1.0f, 0.3f, 0.01f},
    {"SCANLINES", PG_SPACE, 3, U_PCT, 0.0f, 1.0f, 0.3f, 0.01f},
    {"REACT", PG_SPACE, 4, U_PCT, 0.0f, 1.0f, 0.5f, 0.01f},
    {"RATE", 255, 255, U_X, 0.0f, 4.0f, 1.0f, 0.05f},
};

/* the choices: ALGORITHM and PRESETS on each page */
enum { D_SHAPE0, D_SHAPE1, D_SHAPE2, D_GEOM0, D_GEOM1, D_GEOM2, D_MIX, D_POSTER, D_FBMODE, D_SYM, NDSC };
static const char *const SHAPE_NAME[PF_NSHAPE] = {"SINE", "TRIANGLE", "SAW", "SQUARE"};
static const char *const GEOM_NAME[PF_NGEOM] = {"LINES", "RINGS", "SPOKES", "CHECKER"};
static const char *const MIX_NAME[PF_NMIX] = {"ADD", "MULTIPLY", "DIFFERENCE", "MAX"};
static const char *const FBMODE_NAME[PF_NFBMODE] = {"MAX", "ADD", "MIX"};
static const char *const SYM_NAME[PF_NSYM] = {"OFF", "MIRROR X", "MIRROR XY", "KALEIDO"};
static const uint8_t DSC_N[NDSC] = {PF_NSHAPE, PF_NSHAPE, PF_NSHAPE, PF_NGEOM, PF_NGEOM, PF_NGEOM, PF_NMIX, 17,
                                    PF_NFBMODE, PF_NSYM};
/* per page: the choice on ALGORITHM, on PRESETS (-1: none) */
static const int8_t PAGE_ALGO[NPAGE] = {D_SHAPE0, D_SHAPE1, D_SHAPE2, D_MIX, D_FBMODE, D_SYM};
static const int8_t PAGE_PRESETS[NPAGE] = {D_GEOM0, D_GEOM1, D_GEOM2, D_POSTER, -1, -1};

typedef struct { float p[NPAR]; uint8_t d[NDSC]; } scene_t;
static scene_t now_s, target;            /* the knobs now; where a recalled scene glides to */
static int gliding;

/* ------------------------------------------------------------------ the scenes */
#define NSCENE 8
typedef struct { uint8_t id; float v; } ov_t;
#define DS(i) (uint8_t)(100 + (i))       /* an override of a choice */
#define END {255, 0.0f}
static const ov_t F1[] = {   /* BARS */
    {OP(0, O_FREQ), 0.53f}, {OP(0, O_SPEED), 0.32f}, {OP(0, O_LEVEL), 1.0f},
    {OP(1, O_FREQ), 0.4f}, {OP(1, O_SPEED), -0.26f}, {OP(1, O_LEVEL), 0.5f}, {OP(0, O_MOD), 0.25f}, {DS(D_GEOM1), GE_RINGS},
    {P_HUE, 0.55f}, {P_CONTRAST, 1.2f}, {P_AMOUNT, 0.55f}, {P_ZOOM, 0.15f}, END};
static const ov_t F2[] = {   /* TUNNEL */
    {OP(0, O_FREQ), 0.62f}, {OP(0, O_SPEED), -0.58f}, {OP(0, O_LEVEL), 1.0f}, {DS(D_SHAPE0), SH_SAW}, {DS(D_GEOM0), GE_RINGS},
    {OP(1, O_FREQ), 0.66f}, {OP(1, O_LEVEL), 1.0f}, {OP(1, O_SPIN), 0.25f}, {DS(D_SHAPE1), SH_SQUARE}, {DS(D_GEOM1), GE_SPOKES},
    {DS(D_MIX), MX_DIFF}, {P_HUE, 0.0f}, {P_SPREAD, 1.5f}, {P_SAT, 1.0f},
    {P_AMOUNT, 0.75f}, {P_ZOOM, 0.35f}, {P_ROTATE, 0.3f}, END};
static const ov_t F3[] = {   /* MOIRE */
    {OP(0, O_FREQ), 0.81f}, {OP(0, O_LEVEL), 1.0f}, {OP(0, O_SPIN), 0.18f},
    {OP(1, O_FREQ), 0.81f}, {OP(1, O_LEVEL), 1.0f}, {OP(1, O_ANGLE), 0.02f}, {OP(1, O_SPIN), -0.18f},
    {DS(D_MIX), MX_MULT}, {P_HUE, 0.1f}, {P_SAT, 0.35f}, {P_SPREAD, 0.4f}, {P_CONTRAST, 1.5f}, END};
static const ov_t F4[] = {   /* PLASMA */
    {OP(0, O_FREQ), 0.4f}, {OP(0, O_SPEED), 0.26f}, {OP(0, O_LEVEL), 0.7f}, {OP(0, O_MOD), 0.6f},
    {OP(1, O_FREQ), 0.33f}, {OP(1, O_SPEED), -0.2f}, {OP(1, O_LEVEL), 0.5f}, {OP(1, O_MOD), 0.5f}, {DS(D_GEOM1), GE_RINGS},
    {OP(2, O_FREQ), 0.45f}, {OP(2, O_ANGLE), 0.25f}, {OP(2, O_SPEED), 0.3f},
    {P_HUE, 0.8f}, {P_SPREAD, 2.0f}, {P_SAT, 1.0f}, {DS(D_FBMODE), FB_MIX}, {P_AMOUNT, 0.5f}, {P_WARP, 0.3f}, END};
static const ov_t F5[] = {   /* KALEIDO */
    {DS(D_SYM), SY_KALEIDO}, {OP(0, O_FREQ), 0.58f}, {OP(0, O_ANGLE), 0.1f}, {OP(0, O_SPIN), 0.15f}, {OP(0, O_SPEED), 0.36f}, {OP(0, O_LEVEL), 1.0f}, {DS(D_SHAPE0), SH_TRI},
    {OP(1, O_FREQ), 0.55f}, {OP(1, O_LEVEL), 0.7f}, {OP(1, O_SPEED), -0.3f}, {DS(D_SHAPE1), SH_SQUARE}, {DS(D_GEOM1), GE_RINGS},
    {DS(D_MIX), MX_DIFF}, {P_SPREAD, 1.0f}, {P_HUE, 0.3f},
    {P_AMOUNT, 0.7f}, {P_ROTATE, 0.2f}, {P_ZOOM, -0.2f}, {P_FBHUE, 0.3f}, END};
static const ov_t F6[] = {   /* BLOOM */
    {OP(0, O_FREQ), 0.5f}, {OP(0, O_SPEED), -0.3f}, {OP(0, O_LEVEL), 1.0f}, {OP(0, O_WIDTH), 0.1f},
    {DS(D_SHAPE0), SH_SQUARE}, {DS(D_GEOM0), GE_RINGS},
    {DS(D_FBMODE), FB_MAX}, {P_AMOUNT, 0.8f}, {P_ZOOM, -0.3f}, {P_ROTATE, 0.5f}, {P_FBHUE, 0.4f}, {P_KEY, 0.3f},
    {P_HUE, 0.15f}, {P_SPREAD, 0.3f}, {P_SAT, 1.0f}, END};
static const ov_t F7[] = {   /* RASTER */
    {OP(0, O_FREQ), 0.72f}, {OP(0, O_ANGLE), 0.25f}, {OP(0, O_SPEED), 0.58f}, {OP(0, O_LEVEL), 1.0f}, {OP(0, O_MOD), 0.4f},
    {DS(D_SHAPE0), SH_SAW}, {OP(1, O_FREQ), 0.26f}, {OP(1, O_SPEED), 0.2f},
    {DS(D_POSTER), 4}, {P_SCAN, 0.8f}, {P_HUE, 0.33f}, {P_SPREAD, 0.0f}, {P_SAT, 0.5f}, {P_AMOUNT, 0.4f}, END};
static const ov_t F8[] = {   /* CHECKER */
    {OP(0, O_FREQ), 0.66f}, {OP(0, O_LEVEL), 1.0f}, {OP(0, O_SPIN), 0.1f}, {OP(0, O_MOD), 0.5f},
    {DS(D_SHAPE0), SH_SQUARE}, {DS(D_GEOM0), GE_CHECKER},
    {OP(1, O_FREQ), 0.4f}, {OP(1, O_SPEED), 0.25f}, {DS(D_GEOM1), GE_RINGS},
    {P_HUE, 0.6f}, {P_SPREAD, 0.5f}, {DS(D_FBMODE), FB_MIX}, {P_AMOUNT, 0.6f}, {P_ZOOM, 0.2f}, END};
static const ov_t *const FACTORY[NSCENE] = {F1, F2, F3, F4, F5, F6, F7, F8};
static const char *const SCENE_NAME[NSCENE] = {"BARS", "TUNNEL", "MOIRE", "PLASMA", "KALEIDO", "BLOOM", "RASTER",
                                               "CHECKER"};
/* the eight scenes as one record: what plat_store keeps over a power-off */
#define STORE_MAGIC 0x31534650u          /* "PFS1" */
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
    pl_memset(s, 0, sizeof *s);
    for (i = 0; i < NPAR; i++) s->p[i] = PAR[i].def;
    s->p[OP(0, O_LEVEL)] = 1.0f;
}

static uint32_t rec_sum(void)            /* FNV-1a over everything after the sum */
{
    const uint8_t *b = (const uint8_t *)&rec.mine;
    uint32_t h = 2166136261u, i, n = (uint32_t)sizeof rec - (uint32_t)((const uint8_t *)&rec.mine - (const uint8_t *)&rec);
    for (i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static void scene_factory(scene_t *s, int k);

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
 * older build can never put a knob out of its range */
static void scenes_load(void)
{
    int i, k;
    if (plat_load(&rec, sizeof rec) == 0 && rec.magic == STORE_MAGIC && rec.len == sizeof rec && rec.sum == rec_sum()) {
        for (k = 0; k < NSCENE; k++) {
            if (!rec.mine[k]) { scene_factory(&scenes[k], k); continue; }
            for (i = 0; i < NPAR; i++) {
                float v = scenes[k].p[i];
                if (!(v >= PAR[i].lo && v <= PAR[i].hi)) scenes[k].p[i] = PAR[i].def;
            }
            for (i = 0; i < NDSC; i++) if (scenes[k].d[i] >= DSC_N[i]) scenes[k].d[i] = 0;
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

static const char *save_text(int rc) { return rc == 0 ? "SAVED" : rc == 1 ? "NOT SAVED: PLAYLOOP SONG" : "SAVE FAILED"; }

static void scene_factory(scene_t *s, int k)
{
    const ov_t *o;
    scene_defaults(s);
    for (o = FACTORY[k]; o->id != 255u; o++) {
        if (o->id >= 100u) s->d[o->id - 100u] = (uint8_t)(int)o->v;
        else s->p[o->id] = o->v;
    }
}

/* ------------------------------------------------------------------ performance keys (white 9..16, held) */
enum { K_INVERT, K_FREEZE, K_STROBE, K_PUNCH, K_KALEIDO, K_HOLD, K_CLEAR, K_BLACK, NPERF };
static const char *const PERF_NAME[NPERF] = {"INVERT", "FREEZE", "STROBE", "PUNCH", "KALEIDO", "HOLD", "CLEAR",
                                             "BLACKOUT"};

/* ------------------------------------------------------------------ state */
static int page, hud_on = 1, running = 1;
static uint32_t perf, prev_keys, prev_buttons, now_ms, last_ms;
static uint16_t master = 800;
static uint32_t frame_no;                /* logical frames so far */
static uint32_t rendered_frame;          /* the frame the last picture covered up to */
static pf_vs_t vs;                       /* the synth state this frame */
static float acc_phase[PF_NOSC], acc_angle[PF_NOSC], acc_hue, acc_warp;
static int first = 1;
static pl_rng_t rng = {0x2545F491u};

/* audio analysis (audio interrupt), as Quantum FM */
static float sr = 44100.0f;
static float a_low, a_high, k_atk, k_rel, k_slow;
static float lp1, lp2, hpl, e_low, e_all, e_hi, slow_low, pk_all = 0.05f, pk_hi = 0.02f;
static uint32_t kick_gap;
static uint8_t kick_armed = 1;
static volatile uint32_t kicks;
static volatile float lvl_all, lvl_hi;
static uint32_t kicks_seen;
static float kick_env;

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

static void hud_show(const char *a, const char *b, float bar)
{
    pl_strncpy(hud_a, a, sizeof hud_a);
    pl_strncpy(hud_b, b ? b : "", sizeof hud_b);
    hud_bar = bar;
    hud_until = now_ms + 1600u;
}

static void par_text(char *b, int n, int p)
{
    float v = now_s.p[p];
    switch (PAR[p].unit) {
    case U_BIP: g_fmt(b, n, "%d", (int)(v * 100.0f + (v < 0.0f ? -0.5f : 0.5f))); break;
    case U_DEG: g_fmt(b, n, "%d DEG", (int)(v * 360.0f + 0.5f) % 360); break;
    case U_FREQ: {
        int c = (int)(0.25f * pl_exp2f(v * 7.585f) * 10.0f + 0.5f);
        g_fmt(b, n, "%d.%d", c / 10, c % 10);
    } break;
    case U_X: {
        int c = (int)(v * 100.0f + 0.5f);
        g_fmt(b, n, "%d.%d%dX", c / 100, c / 10 % 10, c % 10);
    } break;
    default: g_fmt(b, n, "%d", (int)(v * 100.0f + 0.5f)); break;
    }
}

static void hud_par(int p)
{
    char a[24], b[16];
    if (PAR[p].page < NPAGE && PAR[p].page <= PG_C) g_fmt(a, sizeof a, "%s %s", PAGE_NAME[PAR[p].page] + 4, PAR[p].name);
    else pl_strncpy(a, PAR[p].name, sizeof a);
    par_text(b, sizeof b, p);
    hud_show(a, b, (now_s.p[p] - PAR[p].lo) / (PAR[p].hi - PAR[p].lo));
}

static void hud_dsc(int d)
{
    char b[16];
    const char *a = "", *v = b;
    int x = now_s.d[d];
    if (d <= D_SHAPE2) { a = d == 0 ? "A SHAPE" : d == 1 ? "B SHAPE" : "C SHAPE"; v = SHAPE_NAME[x]; }
    else if (d <= D_GEOM2) { a = d == 3 ? "A GEOMETRY" : d == 4 ? "B GEOMETRY" : "C GEOMETRY"; v = GEOM_NAME[x]; }
    else if (d == D_MIX) { a = "MIXER"; v = MIX_NAME[x]; }
    else if (d == D_FBMODE) { a = "FB MODE"; v = FBMODE_NAME[x]; }
    else if (d == D_SYM) { a = "SYMMETRY"; v = SYM_NAME[x]; }
    else { a = "POSTERIZE"; if (x < 2) v = "OFF"; else g_fmt(b, sizeof b, "%d", x); }
    hud_show(a, v, -1.0f);
}

/* ------------------------------------------------------------------ init */
void pf_app_init(float sample_rate)
{
    int i, k;
    sr = sample_rate;
    for (i = 0; i < PF_NOSC; i++)
        for (k = 0; k < NOP; k++) {
            PAR[OP(i, k)] = OSC_PARS[k];
            PAR[OP(i, k)].page = (uint8_t)(PG_A + i);
        }
    for (i = 3 * NOP; i < NPAR; i++) PAR[i] = REST_PARS[i - 3 * NOP];
    scenes_load();
    now_s = scenes[0];
    target = now_s;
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

/* ------------------------------------------------------------------ audio (as Quantum FM) */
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

void pf_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
    if (st == 0xF8u) { mclk_ticks++; mclk_last_ms = now_ms | 1u; return; }
    if (st == 0xFAu || st == 0xFBu || st == 0xFCu) return;
    if ((st & 0xF0u) == 0x90u && d2) {                  /* notes 36..43: the scenes */
        if (d1 >= 36u && d1 < 36u + NSCENE) recall(d1 - 36);
        return;
    }
    if ((st & 0xF0u) == 0xB0u) {
        if (d1 >= 20u && d1 < 20u + NPAR) {             /* CC 20..: every knob, in PAR order */
            int p = d1 - 20;
            now_s.p[p] = target.p[p] = PAR[p].lo + (PAR[p].hi - PAR[p].lo) * (float)d2 / 127.0f;
        } else if (d1 >= 70u && d1 < 70u + NDSC) {     /* CC 70..79: the choices */
            int d = d1 - 70;
            now_s.d[d] = target.d[d] = (uint8_t)(d2 * DSC_N[d] / 128);
        }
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

/* ------------------------------------------------------------------ scenes: recall, store, dice */
static void recall(int k)
{
    target = scenes[k];
    now_s.p[P_RATE] = target.p[P_RATE];
    pl_memcpy(now_s.d, target.d, sizeof now_s.d);       /* choices at once, knobs glide */
    gliding = 1;
    scene_cur = k;
    hud_show(scene_name(k), "", -1.0f);
}

static float rnd(float lo, float hi) { return lo + (hi - lo) * pl_rng_unit(&rng); }

static void dice(void)
{
    int i;
    scene_t s;
    scene_defaults(&s);
    for (i = 0; i < PF_NOSC; i++) {
        s.p[OP(i, O_FREQ)] = rnd(0.2f, 0.8f);
        s.p[OP(i, O_ANGLE)] = rnd(0.0f, 1.0f);
        s.p[OP(i, O_SPEED)] = rnd(-0.6f, 0.6f);
        s.p[OP(i, O_MOD)] = rnd(0.0f, 0.7f) * (float)(int)(pl_rng_next(&rng) & 1u);
        s.p[OP(i, O_LEVEL)] = i == 0 ? 1.0f : rnd(0.0f, 1.0f) * (float)(pl_rng_next(&rng) % 3u != 0u);
        s.p[OP(i, O_SPIN)] = rnd(-0.3f, 0.3f) * (float)(int)(pl_rng_next(&rng) & 1u);
        s.p[OP(i, O_WIDTH)] = (pl_rng_next(&rng) & 1u) ? 0.5f : rnd(0.1f, 0.9f);
        s.d[D_SHAPE0 + i] = (uint8_t)(pl_rng_next(&rng) % PF_NSHAPE);
        s.d[D_GEOM0 + i] = (uint8_t)(pl_rng_next(&rng) % PF_NGEOM);
    }
    s.d[D_MIX] = (uint8_t)(pl_rng_next(&rng) % PF_NMIX);
    s.d[D_FBMODE] = (uint8_t)(pl_rng_next(&rng) % PF_NFBMODE);
    s.d[D_SYM] = (uint8_t)(pl_rng_next(&rng) % 3u == 0u ? pl_rng_next(&rng) % PF_NSYM : 0u);
    s.p[P_HUE] = rnd(0.0f, 1.0f);
    s.p[P_SPREAD] = rnd(0.2f, 2.0f);
    s.p[P_SAT] = rnd(0.5f, 1.0f);
    s.p[P_CONTRAST] = rnd(0.9f, 1.8f);
    s.p[P_AMOUNT] = rnd(0.3f, 0.85f);
    s.p[P_ZOOM] = rnd(-0.4f, 0.4f);
    s.p[P_ROTATE] = rnd(-0.4f, 0.4f);
    s.p[P_FBHUE] = rnd(-0.3f, 0.3f);
    s.p[P_RATE] = now_s.p[P_RATE];
    s.p[P_REACT] = now_s.p[P_REACT];
    target = s;
    pl_memcpy(now_s.d, s.d, sizeof now_s.d);
    gliding = 1;
    hud_show("DICE", "", -1.0f);
}

/* ------------------------------------------------------------------ the knobs -> the synth state */
static float bip2(float v, float range) { return (v < 0.0f ? -v * v : v * v) * range; }   /* fine near 0 */

static void make_state(float dt)
{
    const float *p = now_s.p;
    float R = p[P_REACT], la = pl_clampf(lvl_all, 0.0f, 1.5f), lh = pl_clampf(lvl_hi, 0.0f, 1.5f);
    float t = dt * p[P_RATE] * (mclk_bpm > 0.0f ? mclk_bpm / 120.0f : 1.0f);
    int i;
    if (!running || (perf & (1u << K_FREEZE))) t = 0.0f;
    for (i = 0; i < PF_NOSC; i++) {
        acc_phase[i] = pl_wrap01(acc_phase[i] + bip2(p[OP(i, O_SPEED)], 3.0f) * t);
        acc_angle[i] = pl_wrap01(acc_angle[i] + bip2(p[OP(i, O_SPIN)], 0.5f) * t);
        vs.shape[i] = now_s.d[D_SHAPE0 + i];
        vs.geom[i] = now_s.d[D_GEOM0 + i];
        vs.freq[i] = 0.25f * pl_exp2f(p[OP(i, O_FREQ)] * 7.585f);
        vs.angle[i] = pl_wrap01(p[OP(i, O_ANGLE)] + acc_angle[i]);
        vs.phase[i] = acc_phase[i];
        vs.mod[i] = p[OP(i, O_MOD)];
        vs.level[i] = p[OP(i, O_LEVEL)];
        vs.width[i] = p[OP(i, O_WIDTH)];
    }
    acc_hue = pl_wrap01(acc_hue + bip2(p[P_DRIFT], 0.25f) * t);
    acc_warp = pl_wrap01(acc_warp + bip2(p[P_WSPEED], 0.5f) * t);
    vs.mix = now_s.d[D_MIX];
    vs.poster = now_s.d[D_POSTER] >= 2u ? now_s.d[D_POSTER] : 0u;
    vs.contrast = p[P_CONTRAST];
    vs.hue = pl_wrap01(p[P_HUE] + acc_hue + R * lh * 0.12f);
    vs.spread = p[P_SPREAD];
    vs.sat = p[P_SAT];
    vs.bright = pl_clampf(p[P_BRIGHT] * (1.0f + R * kick_env * 0.6f), 0.0f, 2.0f);
    vs.fbmode = now_s.d[D_FBMODE];
    {
        float a = 1.0f - pl_powf(1.0f - p[P_AMOUNT], 2.5f);   /* the top of the knob is where trails live */
        vs.fb_amt = pl_minf(a, 0.995f);
    }
    vs.fb_zoom = 1.0f + bip2(p[P_ZOOM], 0.08f) + R * kick_env * 0.03f;
    vs.fb_rot = bip2(p[P_ROTATE], 0.01f);
    vs.fb_dx = bip2(p[P_SHIFTX], 0.02f);
    vs.fb_dy = bip2(p[P_SHIFTY], 0.02f);
    vs.fb_hue = bip2(p[P_FBHUE], 0.03f);
    vs.fb_key = p[P_KEY];
    vs.mod[0] = pl_clampf(vs.mod[0] + R * la * 0.4f, 0.0f, 1.0f);
    vs.sym = now_s.d[D_SYM];
    vs.scale = pl_exp2f(p[P_SCALE] * 2.0f);
    vs.warp = p[P_WARP];
    vs.warp_ph = acc_warp;
    vs.scan = p[P_SCAN];
    vs.invert = (perf & (1u << K_INVERT)) != 0u;
    vs.clear = first || (perf & (1u << K_CLEAR)) != 0u;
    first = 0;
    /* the performance keys */
    if (perf & (1u << K_STROBE) && (frame_no & 4u)) vs.bright = 0.0f;
    if (perf & (1u << K_PUNCH)) { vs.fb_zoom = 1.06f; vs.bright = pl_minf(vs.bright * 1.4f, 2.0f); }
    if (perf & (1u << K_KALEIDO)) vs.sym = SY_KALEIDO;
    if (perf & (1u << K_HOLD)) vs.fb_amt = 1.0f;
    if (perf & (1u << K_BLACK)) vs.bright = 0.0f;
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
    pf_leds[B_FX] = LED_GLOW;
    pf_leds[B_SAVE] = LED_GLOW;
    pf_leds[B_REC] = LED_GLOW;
    pf_leds[B_OCTDN] = pf_leds[B_OCTUP] = LED_GLOW;
}

int pf_app_frame(const pf_input_t *in, uint32_t ms)
{
    uint32_t down = in->keys & ~prev_keys, bdown = in->buttons & ~prev_buttons, i, k;
    float dt = pl_u2f(ms - last_ms) * 0.001f;
    int fx = (in->buttons >> B_FX) & 1u, save = (in->buttons >> B_SAVE) & 1u, st0 = plat_input_state();
    static int st_prev;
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
                if (!(perf & b)) hud_show(PERF_NAME[i - 8u], "", -1.0f);
                perf |= b;
            } else perf &= ~b;
        }
    }
    /* black keys 1..6: the pages */
    for (i = 0; i < NPAGE; i++)
        if (down & (1u << BK[i])) { page = (int)i; hud_show(PAGE_NAME[page], "", -1.0f); }

    /* buttons */
    if (bdown & (1u << B_OCTDN)) { page = (page + NPAGE - 1) % NPAGE; hud_show(PAGE_NAME[page], "", -1.0f); }
    if (bdown & (1u << B_OCTUP)) { page = (page + 1) % NPAGE; hud_show(PAGE_NAME[page], "", -1.0f); }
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
    } else if (bdown & (1u << B_HOME)) {
        char b[24];
        int dm, ap;
        plat_stats(&dm, &ap);
        g_fmt(b, sizeof b, "%d MS  AUDIO %d%%", dm, ap);
        hud_show("DRAW", b, -1.0f);
    }
    if (st0 != st_prev) {
        hud_show(st0 == 0 ? "INPUT: COMPUTER" : st0 == 1 ? "INPUT: INTERFACE" : "INTERFACE OK",
                 st0 == 1 ? "LOOKING" : "", -1.0f);
        st_prev = st0;
    }

    /* encoders: K1..K4 the page's knobs (FX held: the second four), SELECT the rate, ALGORITHM / PRESETS the
     * page's choices. A turned knob stops the glide for that knob only. */
    for (k = E_K1; k <= E_K4; k++) {
        int c = in->enc[k], slot = (int)(k - E_K1) + (fx ? 4 : 0), p;
        if (!c) continue;
        for (p = 0; p < NPAR; p++)
            if (PAR[p].page == page && PAR[p].slot == slot) break;
        if (p == NPAR) continue;
        if (PAR[p].unit == U_DEG) now_s.p[p] = pl_wrap01(now_s.p[p] + (float)c * PAR[p].click);
        else now_s.p[p] = pl_clampf(now_s.p[p] + (float)c * PAR[p].click, PAR[p].lo, PAR[p].hi);
        target.p[p] = now_s.p[p];
        hud_par(p);
    }
    if (in->enc[E_SELECT]) {
        now_s.p[P_RATE] = target.p[P_RATE] =
            pl_clampf(now_s.p[P_RATE] + (float)in->enc[E_SELECT] * PAR[P_RATE].click, 0.0f, 4.0f);
        hud_par(P_RATE);
    }
    {
        int ds[2] = {PAGE_ALGO[page], PAGE_PRESETS[page]}, c[2] = {in->enc[E_ALGO], in->enc[E_PRESETS]}, j;
        for (j = 0; j < 2; j++) {
            int d = ds[j], v;
            if (d < 0 || !c[j]) continue;
            v = pl_clampi((int)now_s.d[d] + (c[j] > 0 ? 1 : -1), 0, DSC_N[d] - 1);
            if (d == D_POSTER && v == 1) v = c[j] > 0 ? 2 : 0;
            now_s.d[d] = target.d[d] = (uint8_t)v;
            hud_dsc(d);
        }
    }

    /* the glide to a recalled scene: ~0.5 s */
    if (gliding) {
        float diff = 0.0f;
        int p;
        for (p = 0; p < NPAR; p++) {
            float a = now_s.p[p], b = target.p[p];
            if (PAR[p].unit == U_DEG) {                 /* angles the short way round */
                float d = b - a;
                d -= pl_floorf(d + 0.5f);
                now_s.p[p] = pl_wrap01(a + 0.12f * d);
                diff += pl_absf(d);
            } else {
                now_s.p[p] = a + 0.12f * (b - a);
                diff += pl_absf(b - a);
            }
        }
        if (diff < 0.002f) { now_s = target; gliding = 0; }
    }

    /* the input's kicks */
    k = kicks;
    if (k != kicks_seen) { kicks_seen = k; kick_env = 1.0f; }
    else { kick_env *= 0.85f; if (kick_env < 0.02f) kick_env = 0.0f; }

    make_state(dt);
    hud_shown = hud_on && (int32_t)(hud_until - ms) > 0;
    leds();
    pf_dirty_y0 = 0;
    pf_dirty_y1 = PF_H - 1;
    return 1;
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
    vs.clear = 0;
}

int pf_frame_work(int rows) { return spl_lat ? 1 : pf_synth_work(rows); }

void pf_frame_show(void)
{
    if (spl_lat) { lat_hud = 0; return; }
    pf_synth_show();
    lat_hud = hud_shown;
    if (lat_hud) {                                      /* the overlay into the 1-bit canvas: name, value, a bar */
        g_noclip();
        g_fill(0, HUD_Y, PF_W, HUD_H, C_PAPER);
        g_text(hud_a, 8, HUD_Y + 5, C_INK);
        if (hud_b[0]) g_text_r(hud_b, PF_W - 8, HUD_Y + 5, C_INK);
        if (hud_bar >= 0.0f) {
            int w = (int)(pl_clampf(hud_bar, 0.0f, 1.0f) * (float)(PF_W - 16) + 0.5f);
            g_rect(8, HUD_Y + 23, PF_W - 16, 6, C_INK);
            g_fill(8, HUD_Y + 23, w, 6, C_INK);
        }
    }
}

void pf_render_rows(uint16_t *out, int y0, int n)
{
    int y, x;
    if (spl_lat) { pf_splash_rows(out, y0, n); return; }
    pf_synth_rows(out, y0, n, PF_W);
    if (!lat_hud || y0 + n <= HUD_Y) return;
    for (y = y0 < HUD_Y ? HUD_Y : y0; y < y0 + n; y++) {   /* the overlay: the picture dimmed to a quarter, text white */
        uint16_t *o = out + (y - y0) * PF_W;
        const uint8_t *fb = &g_fb[y * GSTRIDE];
        for (x = 0; x < PF_W; x++)
            o[x] = (fb[x >> 3] & (0x80u >> (x & 7))) ? 0xFFFFu : (uint16_t)((o[x] >> 2) & 0x39E7u);
    }
}

uint32_t pf_app_frames(void) { return frame_no; }      /* (the host simulator's tests) */
int pf_app_scene(void) { return scene_cur; }
