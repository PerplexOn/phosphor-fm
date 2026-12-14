/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM: the mirror formats on the host. Every message is one clean SysEx (F0, 7-bit data, F7) and decodes
 * back to what was sent: the cells exactly, the RGB565 rows run by run. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stddef.h>
#include "../firmware/phosphor/fm1_mirror.h"
#include "pf_synth.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void clean(const uint8_t *m, uint32_t n)
{
    uint32_t i;
    CHECK(n >= 2 && m[0] == 0xF0 && m[n - 1] == 0xF7);
    for (i = 1; i + 1 < n; i++) CHECK(m[i] < 0x80);
}

/* a state with every field away from its default */
static void some_state(pf_vs_t *v)
{
    int i;
    memset(v, 0, sizeof *v);
    for (i = 0; i < PF_NP; i++) {
        const pf_param_t *q = &pf_param[i];
        float t = 0.2f + 0.6f * (float)((i * 37) % 11) / 10.0f;
        v->p[i] = q->kind == PK_F ? q->lo + (q->hi - q->lo) * t : (float)(int)(q->lo + (q->hi - q->lo) * t + 0.5f);
    }
    v->tt_hi = 37.0f; v->tt_lo = 9.123f; v->lv = 0.7f; v->hi = 1.3f; v->kick = 0.45f; v->dg = 0.8f;
    for (i = 0; i < PF_NWAVE; i++) v->wave[i] = 0.9f * sinf((float)i * 0.5f);
    v->inv = 1; v->clr = 0; v->blk = 1;
}

/* a field's value as a number (the patch's whole numbers and choices are floats, the flags bytes) */
static float field_val(const pf_vs_t *s, const pf_field_t *f)
{
    const uint8_t *b = (const uint8_t *)s + f->off;
    float x;
    if (f->kind == PF_F_BYTE && f->off >= sizeof s->p + offsetof(pf_vs_t, p)) return (float)*b;
    memcpy(&x, b, 4);
    return x;
}

/* the parameter stream: one clean SysEx, every field back within its 14-bit step; the viewer's test data */
static void test_params(const char *dir)
{
    static uint8_t m[PF_PACK_MAX];
    pf_vs_t a, b;
    const pf_field_t *f;
    uint32_t n, fr;
    int nf = pf_fields(&f), i;
    some_state(&a);
    n = pf_pack(m, &a, 12345u);
    clean(m, n);
    CHECK(n <= PF_PACK_MAX && n == 9u + 2u * (uint32_t)nf);
    CHECK(m[4] == 0x32 && m[5] == PF_PACK_VERSION);
    memset(&b, 0, sizeof b);
    CHECK(pf_unpack(&b, &fr, m, n));
    CHECK(fr == 12345u);
    for (i = 0; i < nf; i++) {
        float x = field_val(&a, &f[i]), y = field_val(&b, &f[i]);
        if (f[i].kind == PF_F_BYTE) CHECK(x == y);
        else CHECK(fabsf(x - y) <= (f[i].hi - f[i].lo) / 16383.0f);
    }
    { const uint8_t hp[4] = {0x7D, 'F', 'S', 0x30}; CHECK(mir_parse(hp, 4) == MIR_PARAMS); }
    if (dir) {   /* the packet, and what it decodes to, for fm1-mirror's test-params.mjs */
        char path[512];
        FILE *o;
        snprintf(path, sizeof path, "%s/test-params.bin", dir);
        o = fopen(path, "wb"); fwrite(m, 1, n, o); fclose(o);
        snprintf(path, sizeof path, "%s/test-params.json", dir);
        o = fopen(path, "w");
        fprintf(o, "{\"frame\": %u, \"names\": [", (unsigned)fr);
        for (i = 0; i < nf; i++) fprintf(o, "%s\"%s\"", i ? ", " : "", f[i].name);
        fprintf(o, "], \"fields\": [");
        for (i = 0; i < nf; i++) fprintf(o, "%s%.6f", i ? ", " : "", (double)field_val(&b, &f[i]));
        fprintf(o, "]}\n");
        fclose(o);
    }
}

/* mirror_test DIR: also writes the viewer's test data (fm1-mirror: test-cells.mjs) into DIR */
static void write_viewer_data(const char *dir)
{
    static uint8_t m[256];
    uint16_t cells[256];
    char path[512];
    FILE *f;
    uint32_t i, n;
    for (i = 0; i < 256; i++) cells[i] = (uint16_t)(i % 7u == 0u ? 0u : (i * 2654435761u >> 9) & 0x7FFFu);
    snprintf(path, sizeof path, "%s/test-cells-frame.bin", dir);
    f = fopen(path, "wb");
    for (i = 0; i < 256; i += 64) { n = mir_encode_cells(m, cells, i, 64); fwrite(m, 1, n, f); }
    n = mir_cells_end(m);
    fwrite(m, 1, n, f);
    fclose(f);
    snprintf(path, sizeof path, "%s/test-cells.bin", dir);
    f = fopen(path, "wb");
    for (i = 0; i < 256; i++) { uint8_t b[2] = {(uint8_t)cells[i], (uint8_t)(cells[i] >> 8)}; fwrite(b, 1, 2, f); }
    fclose(f);
}

/* the scenes: every value comes back bit for bit; a page's scene decodes; and test-scene.bin/.json for the page */
static void test_scenes(const char *dir)
{
    static uint8_t m[MIR_SC_LEN(MIR_SC_MAX)];
    float v[PF_NP], w[PF_NP];
    uint32_t n, i, k = 99;
    int r;
    for (i = 0; i < PF_NP; i++) v[i] = pf_param[i].lo + (pf_param[i].hi - pf_param[i].lo) * (float)((i * 37u) % 101u) / 100.0f;
    v[2] = -0.0f; v[3] = 1.0f / 3.0f; v[4] = 1e-30f;
    n = mir_encode_scene(m, 5, 1, v, PF_NP);
    clean(m, n);
    CHECK(n == MIR_SC_LEN(PF_NP) && m[4] == 2 && m[5] == 5 && m[6] == 1 && m[7] == PF_NP);
    for (i = 0; i < PF_NP; i++) CHECK(!memcmp(&v[i], &(float){mir_sc_float(m + 8 + 5 * i)}, 4));
    m[4] = 3;                                   /* the same values as the page sends them: 03 k np ... */
    memmove(m + 6, m + 7, n - 7);
    r = mir_decode_scene(m + 1, n - 3, &k, w, PF_NP);
    CHECK(r == (int)PF_NP && k == 5 && !memcmp(v, w, sizeof v));
    CHECK(mir_decode_scene(m + 1, n - 4, &k, w, PF_NP) < 0);   /* a wrong length */
    r = mir_decode_scene(m + 1, n - 3, &k, w, 10);
    CHECK(r == 10);
    { const uint8_t ask[4] = {0x7D, 'F', 'P', 1}; CHECK(mir_sc_ask(ask, 4) && mir_parse(ask, 4) == MIR_NONE); }
    n = mir_encode_scene_rc(m, 127, 1);
    clean(m, n);
    CHECK(n == 8 && m[5] == 127 && m[6] == 1);
    if (dir) {
        char path[512];
        FILE *o;
        n = mir_encode_scene(m, 3, 1, v, PF_NP);
        snprintf(path, sizeof path, "%s/test-scene.bin", dir);
        o = fopen(path, "wb"); fwrite(m, 1, n, o); fclose(o);
        snprintf(path, sizeof path, "%s/test-scene.json", dir);
        o = fopen(path, "w");
        fprintf(o, "{\"k\": 3, \"mine\": 1, \"values\": [");
        for (i = 0; i < PF_NP; i++) fprintf(o, "%s%.9g", i ? ", " : "", (double)v[i]);
        fprintf(o, "]}\n");
        fclose(o);
    }
}

int main(int argc, char **argv)
{
    static uint8_t m[MIR_ROW_MAX];
    static uint16_t cells[256], row[MIR_W], back[MIR_W];
    uint32_t n, i, k, x;
    const uint8_t hello[4] = {0x7D, 'F', 'S', 0x20}, hello_all[4] = {0x7D, 'F', 'S', 0x21}, old[4] = {0x7D, 'F', 'S', 0x10};
    const uint8_t info[4] = {0x7D, 'F', 'L', 1};

    if (argc > 1) write_viewer_data(argv[1]);
    test_params(argc > 1 ? argv[1] : NULL);
    CHECK(mir_parse(hello, 4) == MIR_CELLS);
    CHECK(mir_parse(hello_all, 4) == MIR_CELLS_ALL);
    CHECK(mir_parse(old, 4) == MIR_FAST);
    CHECK(mir_parse(info, 4) == MIR_INFO);

    for (i = 0; i < 256; i++) cells[i] = (uint16_t)((i * 7919u) & 0x7FFFu);
    for (i = 0; i < 256; i += MIR_CELLS_MAX) {      /* cells: 64 to a message, every value back */
        n = mir_encode_cells(m, cells, i, 64);
        clean(m, n);
        CHECK(n == 9 + 3 * 64);
        CHECK(m[4] == 0x22 && (uint32_t)(m[5] | m[6] << 7) == i && m[7] == 64);
        for (k = 0; k < 64; k++)
            CHECK((uint16_t)(m[8 + 3 * k] << 10 | m[9 + 3 * k] << 5 | m[10 + 3 * k]) == cells[i + k]);
    }
    n = mir_cells_end(m);
    clean(m, n);
    CHECK(n == 6 && m[4] == 0x23);

    for (x = 0; x < MIR_W; x++) row[x] = (uint16_t)(x / 15 % 2 ? 0xF81F : x % 15 == 0 ? 0x10A2 : 0xFFFF);
    n = mir_encode_row565(m, row, 200, 30, 239);    /* rows: decode the runs back */
    clean(m, n);
    CHECK((uint32_t)(m[5] | m[6] << 7) == 200 && (uint32_t)(m[7] | m[8] << 7) == 30);
    x = 30;
    for (i = 9; i + 1 < n; i += 4) {
        uint16_t c = (uint16_t)(m[i + 1] | m[i + 2] << 7 | m[i + 3] << 14);
        for (k = 0; k < m[i]; k++) back[x++] = c;
    }
    CHECK(x == MIR_W);
    CHECK(!memcmp(back + 30, row + 30, (MIR_W - 30) * 2));

    n = mir_encode_info(m, "PHOSPHOR FM 1.0", sizeof m);
    clean(m, n);
    test_scenes(argc > 1 ? argv[1] : 0);
    printf(fails ? "mirror: %d FAILED\n" : "mirror: ok\n", fails);
    return fails != 0;
}
