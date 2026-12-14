/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: what a target gives the app, and what it calls.
 *
 *   the target calls:
 *     pf_app_init(sample_rate)          once at start
 *     pf_app_frame(&input, ms)          main loop, ~60 times a second: reads the controls, moves the synth one logical
 *                                       frame on, sets pf_leds[]; returns 1 (the picture always moves; the
 *                                       whole screen: pf_dirty_y0..y1)
 *     pf_frame_begin()                  main loop: starts the next picture (all the logical frames since the
 *                                       last one); pf_frame_work(rows) computes it a few rows at a time (1: done),
 *                                       pf_frame_show() makes it the one pf_render_rows draws (after the last
 *                                       one is on the screen: no tearing)
 *     pf_render_rows(out, y0, n)        main loop: n rows from y0 of that picture, RGB565, GW pixels a row
 *     pf_app_state(&frame)              the newest synth state and its logical frame number (the HD viewer)
 *     pf_app_audio(left, right, n)      audio interrupt: the input (computer or interface) in, -1..1; what the
 *                                       FM-1 plays out (the input, monitored) back in the same buffers
 *     pf_midi(status, d1, d2)           main loop: a MIDI message from the computer (clock, notes, CCs)
 *
 *   the target implements:
 *     plat_version()                    the firmware name and version
 *     plat_uboot()                      the update mode
 *     plat_input_select(iface)          0 the computer's audio (USB device), 1 an audio interface (USB host)
 *     plat_input_state()                0 computer, 1 looking for an interface, 2 an interface streams
 *     plat_stats(&draw_ms, &audio_pct)  the last whole picture's drawing time, the audio interrupt's peak load
 *     plat_load(dst, n)                 the stored scenes record (raw bytes; the app checks them): 0, else none
 *     plat_store(src, n)                keeps it over a power-off: 0 saved, 1 kept (a PlayLoop song in that
 *                                       sector: nothing written), else failed. Stops the sound ~50 ms */
#ifndef PF_APP_H
#define PF_APP_H
#include <stdint.h>

#ifndef PF_VERSION
#define PF_VERSION "0.4.1"
#endif

/* logical buttons (the FM-1's printed labels) */
enum { B_FX, B_SCL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC,
       B_OCTDN, B_OCTUP, NBTN };
/* logical encoders */
enum { E_SELECT, E_ALGO, E_PRESETS, E_K1, E_K2, E_K3, E_K4, NENC };
#define NKEYS 27                         /* note keys, 0 = F3 .. 26 = G5 */

typedef struct {
    uint32_t buttons;                    /* bit per B_* (held) */
    uint32_t keys;                       /* bit per note key (held) */
    int16_t enc[NENC];                   /* clicks since the last frame, + = clockwise */
    uint16_t master;                     /* MASTER pot 0..1023 */
    uint8_t usb;                         /* a host is connected */
} pf_input_t;

/* LED levels, one per control: 41 = 14 buttons then 27 keys */
enum { LED_OFF, LED_GLOW, LED_MID, LED_BREATH, LED_ON };
#define NLEDS (NBTN + NKEYS)
extern uint8_t pf_leds[NLEDS];

#define PF_W 240
#define PF_H 240
extern int pf_dirty_y0, pf_dirty_y1;     /* the rows pf_app_frame changed (inclusive) */

void pf_app_init(float sample_rate);
int pf_app_frame(const pf_input_t *in, uint32_t ms);
void pf_frame_begin(void);
int pf_frame_work(int rows);
void pf_frame_show(void);
void pf_render_rows(uint16_t *out, int y0, int n);
void pf_app_audio(float *left, float *right, int n);
void pf_midi(uint8_t status, uint8_t d1, uint8_t d2);
struct pf_vs;
const struct pf_vs *pf_app_state(uint32_t *frame);
/* the scenes over USB (the HD page's SCENES): k 0..PF_NSCENE-1 a stored scene, PF_SCENE_NOW the knobs */
#define PF_NSCENE 8
#define PF_SCENE_NOW 127
int pf_scene_get(int k, float *v);                       /* its PF_NP values; 1: stored by hand */
int pf_scene_put(int k, const float *v, int n);          /* n values (the rest: defaults); a slot is saved:
                                                            0 done, 1 no free sector, 2 save failed, 3 refused */

const char *plat_version(void);
void plat_uboot(void);
void plat_input_select(int iface);
int plat_input_state(void);
void plat_stats(int *draw_ms, int *audio_pct);
#define PF_STORE_MAGIC 0x32534650u        /* "PFS2": the scenes record's first word (the platform looks for it) */
int plat_load(void *dst, uint32_t n);
int plat_store(const void *src, uint32_t n);

#endif
