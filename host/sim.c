/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM host simulator: runs the app as the FM-1 does (a UI frame every 16 ms, the audio in 128-frame halves
 * between them, the rows the frame changed redrawn into a 240 x 240 RGB565 screen), driven by a script, with a
 * made-up input (kick and hats) or silence, and writes screenshots (PPM).
 *   sim SCRIPT [OUTDIR]
 * Script lines:  film NAME FRAMES (a picture every 16 ms) | dump NAME (the state message, NAME.bin) | drawevery N (a picture every N frames, as a slower FM-1) | mark | wait MS | down CTRL | up CTRL | tap CTRL [MS] | turn ENC CLICKS | pot 0..1023 | shot NAME |
 *                input off | input beat BPM | clock BPM (MIDI clock from the computer) | clock off | note N |
 *                cc N V | iface 0|1 (an interface answers ARP) | expect scene=N | expect changes | expect still |
 *                expect lit | expect dark | expect hud | expect nohud | echo TEXT |
 *                snap (the knobs now) | expect knobs (as at the snap) | expect other (not) | reboot (power off and
 *                on: the stored scenes stay) | playloop 0|1 (a PlayLoop song in the scenes' sector)
 * CTRL: PLAY ARP GLO HOME FX SAVE REC OCT- OCT+ | w1..w16 (white keys) | b1..b11 (black keys)
 * ENC: SELECT ALGO PRESETS K1 K2 K3 K4 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#include "../app/pf_app.h"
#include "../app/pf_synth.h"

uint32_t pf_app_frames(void);
int pf_app_scene(void);
static int draw_every = 1;
static uint32_t frames_seen;

#define SR 44117.647
#define HALF 128
static const unsigned char WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const unsigned char BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static pf_input_t in;
static uint32_t ms;
static double sample_acc, t_in;
static uint16_t screen[PF_H * PF_W], marked[PF_H * PF_W];
static float peak;
static long nan_seen, frames_drawn, rows_drawn;
static double render_s;
static const char *outdir = "out";
static double beat_bpm, clock_bpm, clock_acc;
static int iface_ok, input_sel;

const char *plat_version(void) { return "PHOSPHOR FM (SIM)"; }
void plat_uboot(void) { printf("[uboot requested]\n"); }
void plat_input_select(int iface) { input_sel = iface; }
int plat_input_state(void) { return !input_sel ? 0 : iface_ok ? 2 : 1; }
void plat_stats(int *draw_ms, int *audio_pct) { *draw_ms = 0; *audio_pct = 0; }
/* the flash: one record in RAM (survives "reboot"), "playloop 1" makes the sector a PlayLoop song's */
static unsigned char sim_flash[0xF00];
static int sim_flash_set, sim_playloop;
static pf_vs_t snapped;
int plat_load(void *dst, uint32_t n)
{
    if (!sim_flash_set || n > sizeof sim_flash) return -1;
    memcpy(dst, sim_flash, n);
    return 0;
}
int plat_store(const void *src, uint32_t n)
{
    if (n > sizeof sim_flash) return -1;
    if (sim_playloop) return 1;
    memcpy(sim_flash, src, n);
    sim_flash_set = 1;
    return 0;
}

/* the made-up input: a kick (a falling sine) on every beat, a hat (noise) on every off-beat eighth */
static float beat_sample(void)
{
    double spb = 60.0 / beat_bpm, t = fmod(t_in, spb), th = fmod(t_in + spb / 2.0, spb);
    float s = 0.0f;
    if (t < 0.25) s += (float)(0.8 * sin(2.0 * M_PI * (50.0 * t + 60.0 * (1.0 - exp(-t * 30.0)) / 30.0)) * exp(-t * 9.0));
    if (th < 0.04) s += (float)(0.25 * ((double)rand() / RAND_MAX * 2.0 - 1.0) * exp(-th * 90.0));
    return s;
}

static void audio_half(void)
{
    float l[HALF], r[HALF];
    int i;
    for (i = 0; i < HALF; i++) {
        float s = beat_bpm > 0.0 ? beat_sample() : 0.0f;
        l[i] = r[i] = s;
        t_in += 1.0 / SR;
    }
    pf_app_audio(l, r, HALF);
    for (i = 0; i < HALF; i++) {
        float a = fabsf(l[i]) > fabsf(r[i]) ? fabsf(l[i]) : fabsf(r[i]);
        if (l[i] != l[i] || r[i] != r[i]) nan_seen++;
        if (a > peak) peak = a;
    }
}

static void frame(void)
{
    if (pf_app_frame(&in, ms) && ++frames_seen % (uint32_t)draw_every == 0u) {
        clock_t c0 = clock();
        pf_frame_begin();
        while (!pf_frame_work(4)) {}
        pf_frame_show();
        pf_render_rows(&screen[pf_dirty_y0 * PF_W], pf_dirty_y0, pf_dirty_y1 - pf_dirty_y0 + 1);
        render_s += (double)(clock() - c0) / CLOCKS_PER_SEC;
        frames_drawn++;
        rows_drawn += pf_dirty_y1 - pf_dirty_y0 + 1;
    }
    memset(in.enc, 0, sizeof in.enc);
}

static void step_ms(uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        ms++;
        sample_acc += SR / 1000.0;
        while (sample_acc >= HALF) { sample_acc -= HALF; audio_half(); }
        if (clock_bpm > 0.0) {
            clock_acc += clock_bpm * 24.0 / 60000.0;
            while (clock_acc >= 1.0) { clock_acc -= 1.0; pf_midi(0xF8, 0, 0); }
        }
        if (ms % 16u == 0u) frame();
    }
}

static void shot(const char *name)
{
    char path[256];
    FILE *f;
    int i;
    snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
    f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6\n%d %d\n255\n", PF_W, PF_H);
    for (i = 0; i < PF_W * PF_H; i++) {
        uint16_t c = screen[i];
        unsigned char p[3];
        p[0] = (unsigned char)(((c >> 11) & 31) * 255 / 31);
        p[1] = (unsigned char)(((c >> 5) & 63) * 255 / 63);
        p[2] = (unsigned char)((c & 31) * 255 / 31);
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}

static int lit_pixels(int y0, int y1)
{
    int n = 0, i;
    for (i = y0 * PF_W; i < (y1 + 1) * PF_W; i++) n += screen[i] != 0;
    return n;
}

static int ctrl(const char *n, uint32_t **word, uint32_t *bit)
{
    int k;
    *word = &in.buttons;
    if (!strcmp(n, "PLAY")) { *bit = 1u << B_PLAY; return 1; }
    if (!strcmp(n, "OCT-")) { *bit = 1u << B_OCTDN; return 1; }
    if (!strcmp(n, "OCT+")) { *bit = 1u << B_OCTUP; return 1; }
    if (!strcmp(n, "ARP")) { *bit = 1u << B_ARP; return 1; }
    if (!strcmp(n, "GLO")) { *bit = 1u << B_GLO; return 1; }
    if (!strcmp(n, "HOME")) { *bit = 1u << B_HOME; return 1; }
    if (!strcmp(n, "FX")) { *bit = 1u << B_FX; return 1; }
    if (!strcmp(n, "SAVE")) { *bit = 1u << B_SAVE; return 1; }
    if (!strcmp(n, "REC")) { *bit = 1u << B_REC; return 1; }
    *word = &in.keys;
    if (n[0] == 'w' && (k = atoi(n + 1)) >= 1 && k <= 16) { *bit = 1u << WK[k - 1]; return 1; }
    if (n[0] == 'b' && (k = atoi(n + 1)) >= 1 && k <= 11) { *bit = 1u << BK[k - 1]; return 1; }
    return 0;
}

static int enc_of(const char *n)
{
    static const char *const N[NENC] = {"SELECT", "ALGO", "PRESETS", "K1", "K2", "K3", "K4"};
    int i;
    for (i = 0; i < NENC; i++) if (!strcmp(n, N[i])) return i;
    return -1;
}

int main(int argc, char **argv)
{
    FILE *sc;
    char line[256];
    int fails = 0, lineno = 0;
    if (argc < 2) { fprintf(stderr, "sim SCRIPT [OUTDIR]\n"); return 2; }
    if (argc > 2) outdir = argv[2];
    mkdir(outdir, 0755);
    sc = fopen(argv[1], "r");
    if (!sc) { perror(argv[1]); return 2; }
    in.master = 1023;
    pf_app_init((float)SR);
    while (fgets(line, sizeof line, sc)) {
        char a[64] = "", b[64] = "";
        uint32_t *w, bit;
        int n;
        lineno++;
        if (line[0] == '#' || line[0] == '\n') continue;
        n = sscanf(line, "%63s %63s", a, b);
        if (n < 1) continue;
        if (!strcmp(a, "wait")) step_ms((uint32_t)atoi(b));
        else if (!strcmp(a, "down") && ctrl(b, &w, &bit)) { *w |= bit; step_ms(20); }
        else if (!strcmp(a, "up") && ctrl(b, &w, &bit)) { *w &= ~bit; step_ms(20); }
        else if (!strcmp(a, "tap") && ctrl(b, &w, &bit)) {
            int hold = 0;
            sscanf(line, "%*s %*s %d", &hold);
            *w |= bit; step_ms(hold > 0 ? (uint32_t)hold : 40u); *w &= ~bit; step_ms(20);
        } else if (!strcmp(a, "turn")) {
            int e = enc_of(b), c = 0;
            sscanf(line, "%*s %*s %d", &c);
            if (e < 0) { printf("line %d: no encoder %s\n", lineno, b); fails++; }
            else { in.enc[e] = (int16_t)(in.enc[e] + c); step_ms(20); }
        } else if (!strcmp(a, "pot")) in.master = (uint16_t)atoi(b);
        else if (!strcmp(a, "shot")) shot(b);
        else if (!strcmp(a, "film")) {           /* film NAME FRAMES: a screenshot every 16 ms */
            int nf = 0, f;
            char nm[96];
            sscanf(line, "%*s %*s %d", &nf);
            for (f = 0; f < nf; f++) { step_ms(16); snprintf(nm, sizeof nm, "%s_%03d", b, f); shot(nm); }
        }
        else if (!strcmp(a, "dump")) {              /* the synth state as the HD viewer receives it */
            static uint8_t m[PF_PACK_MAX];
            char path[256];
            uint32_t f;
            const pf_vs_t *v = pf_app_state(&f);
            FILE *o;
            snprintf(path, sizeof path, "%s/%s.bin", outdir, b);
            o = fopen(path, "wb");
            if (o) { fwrite(m, 1, pf_pack(m, v, f), o); fclose(o); }
        } else if (!strcmp(a, "mark")) memcpy(marked, screen, sizeof screen);
        else if (!strcmp(a, "drawevery")) draw_every = atoi(b) > 0 ? atoi(b) : 1;
        else if (!strcmp(a, "input")) {
            beat_bpm = 0.0;
            if (!strcmp(b, "beat")) sscanf(line, "%*s %*s %lf", &beat_bpm);
        } else if (!strcmp(a, "clock")) clock_bpm = !strcmp(b, "off") ? 0.0 : atof(b);
        else if (!strcmp(a, "note")) { pf_midi(0x90, (uint8_t)atoi(b), 100); step_ms(20); }
        else if (!strcmp(a, "cc")) {
            int v = 0;
            sscanf(line, "%*s %*s %d", &v);
            pf_midi(0xB0, (uint8_t)atoi(b), (uint8_t)v);
            step_ms(20);
        } else if (!strcmp(a, "iface")) iface_ok = atoi(b);
        else if (!strcmp(a, "snap")) snapped = *(const pf_vs_t *)pf_app_state(NULL);
        else if (!strcmp(a, "reboot")) { pf_app_init((float)SR); step_ms(20); }
        else if (!strcmp(a, "playloop")) sim_playloop = atoi(b);
        else if (!strcmp(a, "expect")) {
            int ok = 1;
            if (!strncmp(b, "scene=", 6)) ok = pf_app_scene() == atoi(b + 6) - 1;
            else if (!strncmp(b, "changes", 7)) {       /* the picture moved since the last 'mark' */
                ok = memcmp(screen, marked, sizeof screen) != 0;
            } else if (!strncmp(b, "still", 5)) ok = memcmp(screen, marked, 200 * PF_W * 2) == 0;
            else if (!strcmp(b, "lit")) ok = lit_pixels(0, 199) > 200;
            else if (!strcmp(b, "dark")) ok = lit_pixels(0, 199) == 0;
            else if (!strcmp(b, "hud")) ok = screen[(PF_H - 20) * PF_W + 8] == 0xFFFFu || lit_pixels(206, 239) > 0;
            else if (!strcmp(b, "nohud")) ok = 1;
            else if (!strcmp(b, "knobs") || !strcmp(b, "other")) {   /* the knob-set part of the state (no phases) */
                const pf_vs_t *s = (const pf_vs_t *)pf_app_state(NULL);
                int i, same = s->mix == snapped.mix && s->fbmode == snapped.fbmode && s->sym == snapped.sym &&
                              fabsf(s->contrast - snapped.contrast) < 1e-3f && fabsf(s->spread - snapped.spread) < 1e-3f;
                for (i = 0; i < PF_NOSC; i++)
                    same = same && s->shape[i] == snapped.shape[i] && s->geom[i] == snapped.geom[i] &&
                           fabsf(s->freq[i] - snapped.freq[i]) < 1e-3f && fabsf(s->level[i] - snapped.level[i]) < 1e-3f &&
                           fabsf(s->width[i] - snapped.width[i]) < 1e-3f && fabsf(s->mod[i] - snapped.mod[i]) < 1e-3f;
                ok = !strcmp(b, "knobs") ? same : !same;
            }
            else ok = 0;
            if (!ok) { printf("line %d: expect %s FAILED (scene %d)\n", lineno, b, pf_app_scene() + 1); fails++; }
        } else if (!strcmp(a, "echo")) printf("%s", line + 5);
        else { printf("line %d: ? %s", lineno, line); fails++; }
    }
    printf("frames drawn %ld (rows %ld), %.2f ms a picture on this computer; peak %.3f, NaN %ld, logical frames %u\n",
           frames_drawn, rows_drawn, frames_drawn ? render_s * 1000.0 / (double)frames_drawn : 0.0,
           (double)peak, nan_seen, (unsigned)pf_app_frames());
    if (nan_seen) fails++;
    printf(fails ? "FAILED (%d)\n" : "ok\n", fails);
    return fails ? 1 : 0;
}
