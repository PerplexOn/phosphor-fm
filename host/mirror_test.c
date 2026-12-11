/* SPDX-License-Identifier: GPL-3.0-only
 * Phosphor FM (from Tapform FM): the mirror formats on the host. Every message is one clean SysEx (F0, 7-bit data, F7) and decodes
 * back to what was sent: the cells exactly, the RGB565 rows run by run. */
#include <stdio.h>
#include <string.h>
#include <math.h>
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
    for (i = 0; i < PF_NOSC; i++) {
        v->shape[i] = (uint8_t)(i + 1); v->geom[i] = (uint8_t)(3 - i);
        v->freq[i] = 1.5f + 7.0f * (float)i; v->angle[i] = 0.1f + 0.3f * (float)i; v->phase[i] = 0.9f - 0.2f * (float)i;
        v->mod[i] = 0.25f * (float)i; v->level[i] = 1.0f - 0.3f * (float)i; v->width[i] = 0.2f + 0.25f * (float)i;
    }
    v->mix = MX_DIFF; v->poster = 5; v->contrast = 1.7f; v->hue = 0.42f; v->spread = 2.2f; v->sat = 0.6f;
    v->bright = 1.3f; v->fbmode = FB_MIX; v->fb_amt = 0.93f; v->fb_zoom = 1.012f; v->fb_rot = -0.004f;
    v->fb_dx = 0.003f; v->fb_dy = -0.011f; v->fb_hue = 0.02f; v->fb_key = 0.35f; v->sym = SY_KALEIDO; v->scale = 1.4f;
    v->warp = 0.3f; v->warp_ph = 0.77f; v->scan = 0.5f; v->invert = 1; v->clear = 0;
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
        const uint8_t *pa = (const uint8_t *)&a + f[i].off, *pb = (const uint8_t *)&b + f[i].off;
        if (f[i].kind == PF_F_BYTE) CHECK(*pa == *pb);
        else {
            float x, y;
            memcpy(&x, pa, 4); memcpy(&y, pb, 4);
            CHECK(fabsf(x - y) <= (f[i].hi - f[i].lo) / 16383.0f);
        }
    }
    { const uint8_t hp[4] = {0x7D, 'F', 'S', 0x30}; CHECK(mir_parse(hp, 4) == MIR_PARAMS); }
    if (dir) {   /* the packet, and what it decodes to, for fm1-mirror's test-params.mjs */
        char path[512];
        FILE *o;
        snprintf(path, sizeof path, "%s/test-params.bin", dir);
        o = fopen(path, "wb"); fwrite(m, 1, n, o); fclose(o);
        snprintf(path, sizeof path, "%s/test-params.json", dir);
        o = fopen(path, "w");
        fprintf(o, "{\"frame\": %u, \"fields\": [", (unsigned)fr);
        for (i = 0; i < nf; i++) {
            const uint8_t *pb = (const uint8_t *)&b + f[i].off;
            float y;
            if (f[i].kind == PF_F_BYTE) y = (float)*pb; else memcpy(&y, pb, 4);
            fprintf(o, "%s%.6f", i ? ", " : "", (double)y);
        }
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

    n = mir_encode_info(m, "TAPFORM FM 1.0", sizeof m);
    clean(m, n);
    printf(fails ? "mirror: %d FAILED\n" : "mirror: ok\n", fails);
    return fails != 0;
}
