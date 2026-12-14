/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the FM-1 side. Boot, the two interrupts (TIMER5 10 kHz: key scan, ms, USB; ALNK0: audio, with the
 * USB audio input read in), the screen (the synth's rows, 8 at a time, only the rows that changed), the LEDs, the
 * mirror, the input switch (computer or an audio interface on the USB port), the USB update entry. PlayLoop FM's
 * platform layer (PerplexOn/playloop-fm) on Felucca's base: felucca-bsp's
 * chip layer and FM-1 board code, and the boot order, boot-loop guard and update hooks of Felucca's main.c and
 * ota_hw.c (GPL-3.0-only, (C) Leo Kuroshita, Hugelton Instruments). The audio interface as murmur
 * (substatica/murmur-fm1) hosts one. */

/* ------------------------------------------------------------ the panel (Felucca panel.c defaults) */
static const uint8_t PANEL_BTN[NBTN] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 0, 1};
static const uint8_t PANEL_ENC[NENC] = {0, 1, 6, 2, 3, 4, 5};

#ifdef PL_DIAG
void plat_diag(int stage);
#define PL_DIAG_MARK(n) plat_diag(n)
#else
#define PL_DIAG_MARK(n) ((void)0)
#endif

/* ------------------------------------------------------------ boot guard */
#define BOOTGUARD_MAGIC 0x50464231u          /* "PFB1" */
/* Not static, and volatile: .noinit holds whatever the last run (or power-on) left (PlayLoop FM's lesson) */
volatile struct { uint32_t magic, pending, failed; } pf_bootguard __attribute__((section(".noinit")));
#define bootguard pf_bootguard
static volatile uint32_t audio_halves, audio_late, audio_max_us;
static volatile uint8_t in_audio;
static volatile uint32_t t5_nested_ticks;
static uint8_t flash_ok;

/* ------------------------------------------------------------ audio */
#define HALF_WORDS (HALF_FRAMES * 2u)
#define FS_HZ 44117.647f                     /* 24 MHz / 544: the I2S clock (Felucca audio.c DAC_TICKS) */
#define OUT_SCALE 4194176.0f                 /* full scale -> 24-bit at -6 dBFS, as Felucca (Q15 << 7) */
#define IN_SCALE (1.0f / 8388608.0f)         /* uac_play's 24-bit (16-bit x 256) -> -1..1 */
static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));
static float aL[HALF_FRAMES], aR[HALF_FRAMES];
static int32_t in_tmp[HALF_WORDS];
#if FELUCCA_UAC
static int32_t uac_tmp[HALF_WORDS];
#endif

static void audio_silence(void)              /* IRQs off: the DMA would loop stale audio (buzz) */
{
    uint32_t i;
    for (i = 0; i < 2u * HALF_WORDS; i++) abuf[i] = 0;
}

void fm1_alnk0_irq(void)                     /* via isr_alnk0 (bsp/chip/fm1_isr.S) */
{
    uint8_t p;
    uint32_t t0;
    in_audio = 1;                            /* TIMER5 nests from here on */
    p = fm1_audio_pending();
    t0 = fm1_ticks();
    t5_nested_ticks = 0;
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), i, us;
        int32_t *o = &abuf[half * HALF_WORDS];
#if FELUCCA_UAC
        uac_render_start();
#endif
        /* the input: the computer's audio (device mode) or the interface's (host mode), from the one ring */
        for (i = 0; i < HALF_WORDS; i++) in_tmp[i] = 0;
        uac_play(in_tmp, HALF_FRAMES, 4096u);
        for (i = 0; i < HALF_FRAMES; i++) {
            aL[i] = (float)in_tmp[2u * i] * IN_SCALE;
            aR[i] = (float)in_tmp[2u * i + 1u] * IN_SCALE;
        }
        pf_app_audio(aL, aR, (int)HALF_FRAMES);
        for (i = 0; i < HALF_FRAMES; i++) {
            o[2u * i] = (int32_t)(aL[i] * OUT_SCALE);
            o[2u * i + 1u] = (int32_t)(aR[i] * OUT_SCALE);
        }
#if FELUCCA_UAC
        if (uac.feed) {                      /* the USB audio input wants full-scale 24 bit */
            for (i = 0; i < HALF_WORDS; i++) {
                int32_t v = o[i] * 2;
                uac_tmp[i] = v > 8388607 ? 8388607 : v < -8388607 ? -8388607 : v;
            }
            uac_tap(uac_tmp, HALF_FRAMES);
        }
#endif
        fm1_audio_ack_half();
        audio_halves++;
        us = (fm1_ticks() - t0 - t5_nested_ticks) / FM1_TICKS_PER_US;
        if (us > audio_max_us) audio_max_us = us;
        if (fm1_audio_free_half() != half) audio_late++;
    }
    in_audio = 0;
}
extern void isr_alnk0(void);

/* ------------------------------------------------------------ TIMER5: scan, ms, USB */
void fm1_timer5_irq(void)
{
    static uint32_t sub, owed, last, acc;
    uint32_t t0 = fm1_ticks(), usb_due = sub % 5u == 0u;
    fm1_timer5_ack();
    fm1_input_tick();
    acc += t0 - last;                        /* milliseconds from the 24 MHz TIMER4 */
    last = t0;
    while (acc >= 1000u * FM1_TICKS_PER_US) {
        acc -= 1000u * FM1_TICKS_PER_US;
        fm1_ms++;
    }
    if (usb_due) owed |= 1u;                 /* 2 kHz: all USB SIE traffic lives here */
    if (++sub == 10u) sub = 0;
    if (in_audio) {                          /* nested in the render: only the audio streams */
        if (usb_due) {
            uac_service();                   /* device mode: the computer's packets in, ours out */
            usb_host_audio_poll();           /* host mode: the interface's packets (murmur, JIANT FM V10.6c) */
        }
        t5_nested_ticks += fm1_ticks() - t0;
        return;
    }
    if (owed & 1u) usb_poll();
    owed = 0;
}
extern void isr_timer5(void);

/* ------------------------------------------------------------ the screen */
/* ST7789 240 x 240 on SPI1 (bsp/boards/fm1/fm1_lcd_hw.h); RGB565 sent high byte first. Polled DMA from RAM. The app
 * says which rows changed; they are rendered 8 at a time into one strip while the other strip's DMA runs. A new
 * picture starts only when the last is out (the app latches its state then: no tearing). The 1-bit canvas (pl_gfx)
 * is for the update and crash screens. */
#define STRIP 8u
static uint16_t strip[2][GW * STRIP] PL_POOL;
static uint8_t lcd_busy;
static uint8_t lcd_small[8];
static uint8_t sb;                           /* the strip to render into next */
static int16_t pend_y0, pend_y1 = GH - 1;    /* rows still to draw (y0 > y1: none); the first picture: all */
static int16_t r_y = -1, r_y1;               /* the picture being drawn: next row, last row (r_y < 0: none) */
static uint32_t frames_out;
static uint32_t pic_t0, pic_ms;
static uint8_t job;                          /* the next picture: 0 none, 1 being computed, 2 waiting for the screen */
static int16_t job_y0, job_y1;
static uint32_t job_t0;
#define JOB_ROWS 4                           /* synth rows (of 120) per main-loop round */              /* the picture being drawn: its start; the last whole one's time */

static void lcd_sync(void)
{
    if (!lcd_busy) return;
    fm1_lcd_wait();
    fm1_lcd_deselect();
    lcd_busy = 0;
}
static void lcd_cmd(uint8_t c)
{
    lcd_sync();
    fm1_lcd_send_cmd(c);
    fm1_lcd_wait();
    fm1_lcd_deselect();
}
static void lcd_data(const void *p, uint32_t n)
{
    if (!n) return;
    lcd_sync();
    fm1_lcd_send_data(p, n);
    lcd_busy = 1;
}
static void lcd_data_wait(const void *p, uint32_t n) { lcd_data(p, n); lcd_sync(); }
static void lcd_window(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    lcd_sync();
    lcd_small[0] = (uint8_t)(x0 >> 8); lcd_small[1] = (uint8_t)x0;
    lcd_small[2] = (uint8_t)(x1 >> 8); lcd_small[3] = (uint8_t)x1;
    lcd_cmd(0x2A);
    lcd_data_wait(lcd_small, 4);
    lcd_small[4] = (uint8_t)(y0 >> 8); lcd_small[5] = (uint8_t)y0;
    lcd_small[6] = (uint8_t)(y1 >> 8); lcd_small[7] = (uint8_t)y1;
    lcd_cmd(0x2B);
    lcd_data_wait(lcd_small + 4, 4);
    lcd_cmd(0x2C);
}
static void lcd_init(void)
{
    static const uint8_t colmod = 0x55, madctl = 0x00;
    fm1_lcd_hw_init();
    fm1_delay_ms(50);
    lcd_cmd(0x01);                           /* SWRESET */
    fm1_delay_ms(150);
    lcd_cmd(0x11);                           /* SLPOUT */
    fm1_delay_ms(120);
    lcd_cmd(0x3A); lcd_small[0] = colmod; lcd_data_wait(lcd_small, 1);   /* RGB565 */
    lcd_cmd(0x36); lcd_small[0] = madctl; lcd_data_wait(lcd_small, 1);   /* top-left origin, RGB */
    lcd_cmd(0x21);                           /* INVON: IPS */
    lcd_cmd(0x13);                           /* NORON */
    lcd_cmd(0x29);                           /* DISPON */
    fm1_lcd_baud(4);                         /* 12 MHz for the start (Felucca's), 60 MHz once running */
}
static inline uint16_t swap16(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

static void mir_rows_from(const uint16_t *rows, uint32_t y0, uint32_t n);

static void scr_strip(void)                  /* the next 8 rows of the picture: render, mirror, out */
{
    uint32_t n = (uint32_t)(r_y1 - r_y + 1), i, y0 = (uint32_t)r_y;
    uint16_t *s = strip[sb];
    if (n > STRIP) n = STRIP;
    pf_render_rows(s, (int)y0, (int)n);
    mir_rows_from(s, y0, n);
    for (i = 0; i < GW * n; i++) s[i] = swap16(s[i]);
    lcd_window(0, y0, GW - 1u, y0 + n - 1u);   /* (waits for the other strip's DMA) */
    lcd_data(s, GW * n * 2u);
    sb ^= 1u;
    r_y = (int16_t)(y0 + n);
    if (r_y > r_y1) {
        r_y = -1;
        frames_out++;
        if (r_y1 >= GH - 1 && pic_t0) pic_ms = fm1_ms - pic_t0;   /* (whole pictures only) */
    }
}

static void lcd_drain(void) { while (r_y >= 0) scr_strip(); lcd_sync(); }

/* the 1-bit canvas, the whole screen, waiting (update, update mode, crash): white on black */
static void lcd_mono(void)
{
    uint32_t band, y, x;
    const uint16_t ink = swap16(0xFFFFu), paper = swap16(0x0000u);
    lcd_sync();
    lcd_window(0, 0, GW - 1u, GH - 1u);
    for (band = 0; band < GH / STRIP; band++) {
        uint16_t *px = strip[0];
        for (y = band * STRIP; y < band * STRIP + STRIP; y++)
            for (x = 0; x < GW; x++) *px++ = (g_fb[y * GSTRIDE + (x >> 3)] & (0x80u >> (x & 7u))) ? ink : paper;
        lcd_data_wait(strip[0], GW * STRIP * 2u);
    }
    pend_y0 = 0;                             /* the picture again afterwards */
    pend_y1 = GH - 1;
}

static void lcd_solid(uint16_t c)
{
    uint32_t i;
    lcd_sync();
    for (i = 0; i < GW * STRIP; i++) strip[0][i] = swap16(c);
    lcd_window(0, 0, GW - 1u, GH - 1u);
    for (i = 0; i < GH / STRIP; i++) lcd_data_wait(strip[0], GW * STRIP * 2u);
}

/* ------------------------------------------------------------ the mirror: the screen on another device */
/* fm1_mirror.h has the formats; Phosphor FM speaks pfkellogg's row format (RGB565, run-length coded), which every
 * viewer understands (PerplexOn/fm1-mirror falls back to it after 3 s). While a viewer says hello (within
 * MIR_HOLD_MS) each row drawn goes into felucca-bsp's mirror ring as it is rendered; a row with no room in the ring
 * is marked and sent later, rendered again, while the screen is idle. */
static uint8_t mir_on;
static uint32_t mir_seen;
static uint8_t mir_dirty[GH / 8u];           /* bit per row: the viewer lacks it */
static uint8_t mir_msg[MIR_ROW_MAX];
static uint16_t mir_px[MIR_W];
static uint16_t mir_scan;                    /* where mir_pump looks next */

static int mir_put(const uint8_t *b, uint32_t n)   /* a whole message into the ring, or 0: no room */
{
    uint32_t w = mr_w, i;
    if (!usb.config || MRQ - (w - mr_r) < n) return 0;
    for (i = 0; i < n; i++) mr_q[(w + i) % MRQ] = b[i];
    RING_PUBLISH();
    mr_w = w + n;
    return 1;
}

static void mir_all(void)
{
    uint32_t i;
    for (i = 0; i < sizeof mir_dirty; i++) mir_dirty[i] = 0xFFu;
}

static void mir_row(const uint16_t *row, uint32_t y)
{
    if (mir_put(mir_msg, mir_encode_row565(mir_msg, row, y, 0, GW - 1u))) mir_dirty[y >> 3] &= (uint8_t)~(1u << (y & 7u));
    else mir_dirty[y >> 3] |= (uint8_t)(1u << (y & 7u));
}

static void mir_rows_from(const uint16_t *rows, uint32_t y0, uint32_t n)
{
    uint32_t k;
    if (!mir_on) return;
    for (k = 0; k < n; k++) mir_row(rows + k * GW, y0 + k);
}

/* the HD viewer: the synth state every logical frame while it says hello (a frame with no room is skipped: the
 * viewer covers the gap from the frame numbers) */
static uint8_t par_on;
static uint32_t par_seen;
static uint8_t par_msg[PF_PACK_MAX];

static void par_send(uint32_t m)
{
    uint32_t f;
    const pf_vs_t *s;
    if (!par_on) return;
    if (!usb.config || m - par_seen > MIR_HOLD_MS) { par_on = 0; return; }
    s = pf_app_state(&f);
    (void)mir_put(par_msg, pf_pack(par_msg, s, f));
}

static void mir_rx(uint32_t m)               /* a viewer's request (else the frame stays for ota_service) */
{
    const uint8_t *p;
    uint32_t n;
    int r;
    if (!ota_frame_get(&p, &n)) return;
    r = mir_parse(p, n);
    if (r == MIR_NONE) return;
    ota_frame_done();
    if (r == MIR_HELLO || r == MIR_HELLO_ALL) {
        if (!mir_on || r == MIR_HELLO_ALL) mir_all();
        mir_on = 1;
        mir_seen = m;
    } else if (r == MIR_PARAMS) {
        par_on = 1;
        par_seen = m;
    } else if (r == MIR_INFO) {
        (void)mir_put(mir_msg, mir_encode_info(mir_msg, plat_version(), sizeof mir_msg));
    }                                        /* (the fast and cell formats: no answer, the viewer falls back) */
}

static void mir_pump(uint32_t m)             /* the screen is idle: a few rows the viewer still lacks */
{
    uint32_t k, tries;
    if (!mir_on) return;
    if (!usb.config || m - mir_seen > MIR_HOLD_MS) { mir_on = 0; return; }
    for (k = 0; k < 2u; k++) {
        for (tries = 0; tries < GH; tries++) {
            uint32_t y = mir_scan;
            mir_scan = (uint16_t)((mir_scan + 1u) % GH);
            if (mir_dirty[y >> 3] & (1u << (y & 7u))) {
                if (MRQ - (mr_w - mr_r) < 64u) return;   /* the ring is still full: later */
                pf_render_rows(mir_px, (int)y, 1);
                mir_row(mir_px, y);
                break;
            }
        }
        if (tries >= GH) return;
    }
}

#ifdef PL_DIAG
/* Diagnostic build: each start-up stage draws one square (6 per row, stage 1 at the top left), so a photo of the
 * screen says where the start stops. */
static uint16_t diag_row[GW];
void plat_diag(int stage)
{
    static const uint16_t C[6] = {0xF800, 0x07E0, 0x001F, 0xFFE0, 0x07FF, 0xF81F};
    uint32_t k = (uint32_t)(stage - 1), x = 6u + (k % 6u) * 39u, y = 6u + (k / 6u) * 39u, i;
    uint16_t c = swap16(C[k % 6u]), *src = stage == 2 ? strip[0] : diag_row;
    fm1_wdt_feed();
    for (i = 0; i < 33u; i++) src[i] = c;
    lcd_window(x, y, x + 32u, y + 32u);
    for (i = 0; i < 33u; i++) lcd_data_wait(src, 66u);
    fm1_delay_ms(150);
}
#endif

/* ------------------------------------------------------------ LEDs */
static uint8_t led_col[NLEDS], led_bit[NLEDS];

static void leds_map(void)
{
    uint32_t id, p, r;
    for (id = 0; id < NLEDS; id++) {
        uint32_t mid = id < NBTN ? PANEL_BTN[id] : 14u + (id - NBTN);   /* matrix id */
        for (p = 0; p < FM1_NCOL; p++)
            for (r = 1; r < 5u; r++)
                if (FM1_KEYMAP[r][p] == (int8_t)mid) { led_col[id] = (uint8_t)p; led_bit[id] = (uint8_t)(1u << r); }
    }
}

static void leds_out(void)
{
    uint8_t on[FM1_NCOL] = {0}, dim[FM1_NCOL] = {0}, mid[FM1_NCOL] = {0}, br[FM1_NCOL] = {0};
    uint32_t i;
    for (i = 0; i < NLEDS; i++) {
        uint8_t c = led_col[i], b = led_bit[i];
        switch (pf_leds[i]) {
        case LED_ON: on[c] |= b; break;
        case LED_MID: mid[c] |= b; dim[c] |= b; break;
        case LED_BREATH: br[c] |= b; break;
        case LED_GLOW: dim[c] |= b; break;
        default: break;
        }
    }
    for (i = 0; i < FM1_NCOL; i++) {         /* byte writes: the scan reads them any time */
        fm1_led[i] = on[i];
        fm1_led_dim[i] = dim[i];
        fm1_led_mid[i] = mid[i];
        fm1_led_breath[i] = br[i];
    }
}

/* ------------------------------------------------------------ input */
static pf_input_t inp;
static int32_t pot_sm = 800 * 16;

static void input_read(uint32_t ms)
{
    static uint32_t pot_at;
    uint32_t i, b = fm1_in.buttons;
    inp.buttons = 0;
    for (i = 0; i < NBTN; i++)
        if ((b >> PANEL_BTN[i]) & 1u) inp.buttons |= 1u << i;
    inp.keys = fm1_in.notes & ((1u << NKEYS) - 1u);
    for (i = 0; i < NENC; i++) inp.enc[i] = (int16_t)fm1_enc_take(PANEL_ENC[i]);
    if (ms - pot_at >= 40u) {                /* the MASTER pot: polled, smoothed */
        int32_t a = fm1_adc_read(FM1_ADC_MASTER);
        pot_at = ms;
        if (a >= 0) pot_sm += (a * 16 - pot_sm) / 4;
        inp.master = (uint16_t)(pot_sm / 16);
    }
    inp.usb = usb.config != 0;
}

/* ------------------------------------------------------------ the update (ota.c hooks, Felucca ota_hw.c) */
static uint32_t ota_now_ms(void) { return fm1_ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu)) return -8;
    audio_silence();
    return fl_erase4k(off, &took);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n)) return -8;
    return fl_write(off, (const uint8_t *)p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n)
{
    uint8_t *d = (uint8_t *)p;
    while (n) {
        uint32_t k = n > 256u ? 256u : n, f = irq_save();
        int rc = FL_FAR(fl_read_ram)(off, d, k);
        irq_restore(f);
        if (rc) return rc;
        off += k; d += k; n -= k;
    }
    return 0;
}
static void ota_show(uint32_t step, int32_t code)   /* the steps as a bar; a failure: the word */
{
    g_noclip();
    g_clear(C_PAPER);
    g_caps("UPDATE", 72, 92, 4, C_INK);
    g_rect(20, 130, 200, 16, C_INK);
    if (step < 9u) g_fill(22, 132, (int)(step * 196u / 6u), 12, C_INK);
    else g_caps(code == 1 ? "OK" : "FAILED", 20, 156, 3, C_INK);
    lcd_mono();
    if (step >= 9u) fm1_delay_ms(1500);
}
static void ota_commit(const uint8_t *parm)
{
    bootguard.pending = 0;                   /* an intentional reset */
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);
}

/* ------------------------------------------------------------ the input: the computer, or an audio interface */
/* ARP: the app asks, the main loop switches (after 20 ms). In host mode the port hosts a class-compliant audio
 * interface (murmur's patch to felucca-bsp's host); there is no computer then: no USB-MIDI, no mirror, no updates
 * until ARP switches back. Power-on is always device mode, so the installer always finds the FM-1. */
static volatile uint8_t host_on, host_want;
void plat_input_select(int iface) { host_want = (uint8_t)(iface != 0); }
int plat_input_state(void) { return !host_want ? 0 : host_on && uh_aud_on ? 2 : 1; }

void plat_stats(int *draw_ms, int *audio_pct)   /* the audio peak since the last call, as a share of a half */
{
    uint32_t us = audio_max_us;
    audio_max_us = 0;
    *draw_ms = (int)pic_ms;
    *audio_pct = (int)(us * 100u / (HALF_FRAMES * 1000000u / 44118u));
}

/* Behind a USB hub, the FM-1 sometimes attaches before the hub is ready and the host never finishes
 * enumerating it (Marcus: an iPad through a hub saw nothing until the cable went out and in once or twice).
 * The same by itself: attached but not configured 3 s on, drop off the bus; usb_retry attaches again a
 * second later (the gap a host needs to see the device leave). At most 3 times in a row, so a plain charger
 * (no host, never configured) costs nothing after that; configured once, the count starts over. A direct
 * cable that enumerates at once never triggers it. */
static void usb_kick(uint32_t now)
{
    static uint32_t since;
    static uint8_t tries;
#if FELUCCA_USB_HOST
    if (uh.on || uh.want) { since = now; return; }
#endif
    if (usb.config) tries = 0;
    if (!usb.up || usb.config || usb.detached) { since = now; return; }
    if (tries >= 3u || now - since < 3000u)
        return;
    tries++;
    since = now;
    usb.up = 0;                              /* usb_poll (TIMER5) stops before the SIE goes */
    RING_PUBLISH();
    fm1_usb_off();
    usb_retry_ms = now;
}

static void host_service(uint32_t m)
{
    static uint32_t sw_ms;
    static uint8_t sw_wait;
    if (host_want != host_on) {
        if (!sw_wait) { sw_wait = 1; sw_ms = m; }
        else if (m - sw_ms >= 20u) {
            sw_wait = 0;
            host_on = host_want;
            usb_host_switch(host_on);
        }
    }
    usb_host_task(m);
    (void)usb_host_message();                /* (the news: the ARP LED shows the state) */
    if (midi_usb_lost) midi_usb_lost = 0;
    if (midi_in_overflow) { mi_r = mi_w; midi_in_overflow = 0; }
    while (mi_r != mi_w) {                   /* the computer's MIDI: clock, notes, CCs */
        uint32_t p = midi_in_q[mi_r % MQ];
        uint8_t src = midi_in_source[mi_r % MQ];
        RING_PUBLISH();
        mi_r++;
        if (!host_on && src == 1u) pf_midi((uint8_t)(p >> 8), (uint8_t)(p >> 16), (uint8_t)(p >> 24));
    }
}

/* ------------------------------------------------------------ platform services */
/* the scenes record: one 4 KiB sector of the firmware data area (felucca-bsp FL_XDATA1), sector 15 (or the next free one down to 8) in the
 * FM-1 firmwares' common count (0..3 at 0x93000, 4.. from 0xE8000; Marbles FM 16, FM-OS 17..23). PlayLoop FM keeps
 * its songs in the same sectors and lists them in an index in sectors 0/1: a sector a song is listed in is never
 * erased (FM-OS's rule). The record stays below 0xF00 (the update loader's look at each sector). */
#define STORE_FIRST 15                       /* the first choice; if a PlayLoop song lists it, the next one down (to 8) */
#define STORE_LAST 8
#define SECTOR_OFF(s) (0xE8000u + ((s) - 4) * 4096u)
#define PLX_MAGIC 0x58494C50u                /* "PLIX" */
#define PLX_SLOTS 17
#define PLX_SLOT 12                          /* nsec, sec[3], len16, bpm, pats, crc32 */
#define PLX_LEN (8 + PLX_SLOTS * PLX_SLOT + 4)

static uint32_t plx_crc32(const uint8_t *b, uint32_t n)
{
    static const uint32_t T[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *b++;
        c = (c >> 4) ^ T[c & 15u];
        c = (c >> 4) ^ T[c & 15u];
    }
    return ~c;
}
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int store_read(uint32_t off, void *dst, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    while (n) {                              /* 256-byte IRQ-off windows: the audio keeps up */
        uint32_t k = n > 256u ? 256u : n, f = irq_save();
        int rc = FL_FAR(fl_read_ram)(off, d, k);
        irq_restore(f);
        if (rc) return rc;
        off += k; d += k; n -= k;
    }
    return 0;
}

static int playloop_owns(int sector)         /* the newest valid PlayLoop index lists a song in this sector */
{
    static uint8_t r[16 + PLX_LEN];
    uint32_t used = 0, best = 0;
    int sec, k, found = 0;
    for (sec = 0; sec < 2; sec++)
        for (k = 0; k < 16; k++) {
            uint32_t seq, s, i;
            if (store_read(0x93000u + (uint32_t)sec * 4096u + (uint32_t)k * 256u, r, sizeof r)) break;
            if (rd32(r) != PLX_MAGIC || rd32(r + 8) != PLX_LEN || rd32(r + 12) != plx_crc32(r + 16, PLX_LEN)) continue;
            seq = rd32(r + 4);
            if (found && (int32_t)(seq - best) <= 0) continue;
            found = 1;
            best = seq;
            used = 0;
            for (s = 0; s < PLX_SLOTS; s++) {
                const uint8_t *e = r + 16 + 8 + s * PLX_SLOT;
                for (i = 0; i < e[0] && i < 3u; i++) if (e[1 + i] < 32u) used |= 1u << e[1 + i];
            }
        }
    return (int)((used >> sector) & 1u);
}

int plat_load(void *dst, uint32_t n)         /* the first sector (15, 14, ...) that holds our record */
{
    int sec;
    if (!flash_ok || n > 0xF00u) return -1;
    for (sec = STORE_FIRST; sec >= STORE_LAST; sec--) {
        uint32_t magic;
        if (store_read(SECTOR_OFF(sec), &magic, 4u) || magic != PF_STORE_MAGIC) continue;
        return store_read(SECTOR_OFF(sec), dst, n);
    }
    return -1;
}

int plat_store(const void *src, uint32_t n)  /* the first sector no PlayLoop song lists; 1: none free */
{
    static uint8_t buf[0xF00] __attribute__((aligned(4)));   /* the source of a program must be in RAM */
    uint32_t took, i, off;
    int rc, sec;
    if (!flash_ok || n > sizeof buf) return -1;
    for (sec = STORE_FIRST; sec >= STORE_LAST; sec--) if (!playloop_owns(sec)) break;
    if (sec < STORE_LAST) return 1;
    off = SECTOR_OFF(sec);
    if (!FL_XDATA_OK(off, 4096u)) return -1;
    for (i = 0; i < n; i++) buf[i] = ((const uint8_t *)src)[i];
    audio_silence();                         /* the erase stops everything for ~20-50 ms: silence, not a buzz */
    rc = fl_erase4k(off, &took);
    if (!rc) rc = fl_write(off, buf, n);
    return rc ? -1 : 0;
}

const char *plat_version(void) { return "PHOSPHOR FM " PF_VERSION; }

void plat_uboot(void)
{
    fm1_audio_stop();
    lcd_drain();
    g_noclip();
    g_clear(C_PAPER);
    g_caps("UPDATE MODE", 32, 108, 3, C_INK);
    lcd_mono();
    usb_detach();
    fm1_delay_ms(30);
    bootguard.pending = 0;
    fm1_enter_uboot();
}

static void fm1_fault(const fm1_crash_t *c)  /* a fault: the record survives, the screen says so, reset */
{
    char b[16];
    fm1_audio_stop();
    g_noclip();
    g_clear(C_PAPER);
    g_caps("PHOSPHOR CRASH", 8, 8, 3, C_INK);
    g_fmt(b, sizeof b, "VEC %d", (int)c->vec);
    g_caps(b, 8, 40, 2, C_INK);
    {
        static const char H[] = "0123456789ABCDEF";
        uint32_t i, v = c->pc;
        b[0] = 'P'; b[1] = 'C'; b[2] = ' ';
        for (i = 0; i < 8u; i++) b[3 + i] = H[(v >> (28u - 4u * i)) & 15u];
        b[11] = 0;
        g_caps(b, 8, 60, 2, C_INK);
    }
    lcd_mono();
    fm1_delay_ms(3000);
    fm1_reboot();
}

/* ------------------------------------------------------------ main */
static void pf_fm1_main(void)
{
    uint32_t last_frame = 0;
    {
        uint32_t f = irq_save(), id = FL_FAR(fl_jedec_ram)();
        flash_ok = id == 0x856014u || id == 0xB36014u;   /* Puya P25Q80 / UC25HQ80 (units since autumn 2026) */
        irq_restore(f);
    }
#ifdef PL_DIAG
    lcd_init();                              /* the screen first, so every later stage can show */
    lcd_solid(0x0000);
    fm1_lcd_backlight(1);
    plat_diag(1);
    plat_diag(2);
#endif
    if (flash_ok) ota_boot_cleanup();        /* what an interrupted update left behind */
    PL_DIAG_MARK(3);
#ifndef PL_DIAG
    lcd_init();
    lcd_solid(0x0000);
    fm1_lcd_backlight(1);
#endif
    fm1_lcd_baud(0);                         /* 60 MHz (~44 effective), as PlayLoop FM runs it */
    fm1_input_init();
    fm1_adc_init();
    leds_map();
    (void)fm1_adc_read(FM1_ADC_MASTER);      /* (the first conversion after the pin setup: dropped) */
    {
        int32_t a = fm1_adc_read(FM1_ADC_MASTER);
        if (a >= 0) pot_sm = a * 16;
        inp.master = (uint16_t)(pot_sm / 16);
    }
    PL_DIAG_MARK(4);
    pf_app_init(FS_HZ);
    audio_silence();
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
    PL_DIAG_MARK(10);
    usb_start();
    PL_DIAG_MARK(11);
    fm1_timer5_start(isr_timer5, 4);         /* above ALNK0 (3): the scan nests into the render */
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    PL_DIAG_MARK(12);
#ifdef PL_DIAG
    {   /* 13: the timer runs, 14: the audio interrupt renders, 15: one app frame and the LEDs; then the app */
        uint32_t t0 = fm1_ms, h0 = audio_halves, i;
        for (i = 0; i < 400000u && fm1_ms - t0 < 200u; i++) fm1_wdt_feed();
        if (fm1_ms - t0 >= 200u) plat_diag(13);
        for (i = 0; i < 400000u && audio_halves == h0; i++) { fm1_wdt_feed(); fm1_delay_ms(1); }
        if (audio_halves != h0) plat_diag(14);
        input_read(fm1_ms);
        (void)pf_app_frame(&inp, fm1_ms);
        leds_out();
        plat_diag(15);
        fm1_delay_ms(5000);
        fm1_wdt_feed();
        pend_y0 = 0;
        pend_y1 = GH - 1;
    }
#endif

    for (;;) {
        uint32_t m = fm1_ms;
        fm1_wdt_feed();
        usb_retry(m);
        usb_kick(m);                             /* not enumerated behind a hub: attach again */
        if (m > 30000u && bootguard.pending) {   /* it runs: the next boot is not a loop */
            bootguard.pending = 0;
            bootguard.failed = 0;
        }
        host_service(m);                         /* the audio interface, when the port hosts one; MIDI in */
        mir_rx(m);                               /* a mirror viewer's hello (before the installer looks) */
        ota_service();                           /* the installer's handshake */
        if (usb.ota_req) {                       /* and its update: commits and resets, or comes back */
            usb.ota_req = 0;
            lcd_drain();
            if (flash_ok) ota_session();
            pend_y0 = 0;
            pend_y1 = GH - 1;
        }
        if (usb.uboot_req) plat_uboot();         /* SysEx F0 22 24 35 7D F7 from the host */
        {   /* OCT- + OCT+ held 5 s: the update mode (as PlayLoop FM) */
            static uint32_t both_at;
            uint32_t both = (1u << B_OCTDN) | (1u << B_OCTUP);
            if ((inp.buttons & both) != both) both_at = 0;
            else if (!both_at) both_at = m | 1u;
            else if (m - both_at > 5000u) plat_uboot();
        }
        if (m - last_frame >= 16u) {             /* the controls and the app, 60 times a second */
            last_frame = m;
            input_read(m);
            if (pf_app_frame(&inp, m)) {
                par_send(m);
                if (pf_dirty_y0 < pend_y0) pend_y0 = (int16_t)pf_dirty_y0;
                if (pf_dirty_y1 > pend_y1) pend_y1 = (int16_t)pf_dirty_y1;
                if (pend_y0 > pend_y1) { pend_y0 = (int16_t)pf_dirty_y0; pend_y1 = (int16_t)pf_dirty_y1; }
            }
            leds_out();
        }
        /* the next picture is computed a few rows at a time, while the last one goes out to the screen: the
         * controls above (and the HD viewer's states) keep their 62.5 a second however long a picture takes */
        if (job == 0 && pend_y0 <= pend_y1) {   /* start one */
            pf_frame_begin();
            job_t0 = fm1_ms | 1u;
            job = 1;
            job_y0 = pend_y0;
            job_y1 = pend_y1;
            pend_y0 = GH;
            pend_y1 = -1;
        }
        if (job == 1 && pf_frame_work(JOB_ROWS)) job = 2;
        if (job == 2 && r_y < 0) {               /* computed, and the screen is free: show it */
            pf_frame_show();
            pic_t0 = job_y0 == 0 ? job_t0 : 0u;
            r_y = job_y0;
            r_y1 = job_y1;
            job = 0;
        }
        if (r_y >= 0) scr_strip();
        else if (job != 1) mir_pump(m);
    }
}

void fm1_cstart(void)
{
    uint32_t *s, *d;
    fm1_cpu1_stop();                             /* a second core left running by another firmware */
    fm1_time_init();
    fm1_reset_reason();
#ifdef PL_DIAG
    fm1_wdt_arm(0x0F);                           /* 32 s: time to read the screen */
#else
    fm1_wdt_arm(0x0D);
#endif
    if (bootguard.magic != BOOTGUARD_MAGIC) {
        bootguard.magic = BOOTGUARD_MAGIC;
        bootguard.failed = 0;
        bootguard.pending = 0;
    }
    if (bootguard.pending) bootguard.failed++;
    bootguard.pending = 1;
    if (bootguard.failed >= 2u) {                /* two boots that never got going: the update mode */
        bootguard.failed = 0;
        bootguard.pending = 0;
        fm1_enter_uboot();
    }
    fm1_irq_init();
    for (d = _bss_start; d < _bss_end; d++) *d = 0;
    for (d = _pool_start; d < _pool_end; d++) *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++) *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++) *d = *s;   /* the flash driver, run from RAM */
    fm1_mailbox_clear();
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    pf_fm1_main();
    for (;;)
        ;
}
