/*
 * library — a game's soundtrack and effects from one data file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Loads examples/world.json (docs/format.md describes it), checks it,
 * builds its engine and plays 40 seconds as a game might: calm, then
 * the "tension" macro rises over a few bars (the hats come in, the
 * bass filter opens), coins are picked up on the beat, something
 * explodes, and things calm down again. The music is a score, composed
 * afresh every 8 bars (bk_library_update, once a game frame). All the
 * sound design lives in the JSON; this file only knows the names in it.
 *
 * Usage: library [world.json] [out.wav]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bekkr/bekkr.h"

#define SR 48000
#define BLOCK 256
#define SECONDS 40

static void put_u32(FILE *f, unsigned v) {
    unsigned char b[4] = { v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >> 24) & 255 };
    fwrite(b, 1, 4, f);
}
static void put_u16(FILE *f, unsigned v) {
    unsigned char b[2] = { v & 255, (v >> 8) & 255 };
    fwrite(b, 1, 2, f);
}
static void write_header(FILE *f, int frames) {
    unsigned data_bytes = (unsigned)frames * 4u;
    fwrite("RIFF", 1, 4, f); put_u32(f, 36 + data_bytes);
    fwrite("WAVEfmt ", 1, 8, f); put_u32(f, 16);
    put_u16(f, 1); put_u16(f, 2); put_u32(f, SR); put_u32(f, SR * 4);
    put_u16(f, 4); put_u16(f, 16);
    fwrite("data", 1, 4, f); put_u32(f, data_bytes);
}
static void put_sample(FILE *f, float x) {
    int s = (int)lrintf(fmaxf(-1.0f, fminf(1.0f, x)) * 32767.0f);
    put_u16(f, (unsigned)(s & 0xFFFF));
}

static char *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = n >= 0 ? (char *)malloc((size_t)n + 1) : NULL;
    if (text && fread(text, 1, (size_t)n, f) != (size_t)n) { free(text); text = NULL; }
    fclose(f);
    if (text) { text[n] = 0; *len = (size_t)n; }
    return text;
}

int main(int argc, char **argv) {
    const char *in = argc > 1 ? argv[1] : "examples/world.json";
    const char *path = argc > 2 ? argv[2] : "library.wav";
    size_t len;
    char *text = read_file(in, &len);
    if (!text) { fprintf(stderr, "can't read %s\n", in); return 1; }

    bk_json_error err;
    bk_library *lib = bk_library_load(text, len, NULL, &err);
    free(text);
    if (!lib) {
        fprintf(stderr, "%s:%d:%d: %s\n", in, err.line, err.column, err.message);
        return 1;
    }
    char report[2048];
    if (bk_library_check(lib, report, sizeof(report))) { fprintf(stderr, "%s", report); return 1; }
    if (*bk_library_warnings(lib)) fprintf(stderr, "%s", bk_library_warnings(lib));

    bk_engine *e = bk_library_engine(lib, "game", (float)SR);
    if (!e) { fprintf(stderr, "%s\n", bk_library_error(lib)); return 1; }
    const int tension = bk_library_macro(lib, "game", "tension");
    const int sfx = bk_library_strip(lib, "main", "sfx");
    const int coin = bk_library_effect(lib, "effects", "coin");
    const int boom = bk_library_effect(lib, "effects", "boom");

    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "can't write %s\n", path); return 1; }
    const int total = SECONDS * SR;
    write_header(f, total);
    static float l[BLOCK], r[BLOCK];
    float *out[2] = { l, r };
    float peak = 0.0f;
    for (int at = 0; at < total; at += BLOCK) {
        const double t = (double)at / SR, t1 = (double)(at + BLOCK) / SR;
#define AT(s) (t <= (s) && (s) < t1)
        if (AT(8.0)) bk_engine_macro(e, tension, 1.0f, 12.0, BK_NEXT_BAR);   /* the chase begins */
        for (int c = 0; c < 6; c++)                                           /* coins, on the beat */
            if (AT(14.0 + c * 0.6)) bk_engine_sfx(e, sfx, coin, 0.0f, 0.0f, (float)c, 0.8f, BK_NEXT_EIGHTH);
        if (AT(26.0)) bk_engine_sfx(e, sfx, boom, 4.0f, 1.0f, 0.0f, 1.0f, BK_NOW);
        if (AT(27.0)) bk_engine_macro(e, tension, 0.1f, 8.0, BK_NEXT_BAR);   /* and calm */
#undef AT
        if ((at / BLOCK) % 12 == 0) bk_library_update(lib, e);   /* a game frame, ~60 a second */
        int n = total - at < BLOCK ? total - at : BLOCK;
        bk_engine_process(e, NULL, out, n);
        for (int i = 0; i < n; i++) {
            put_sample(f, l[i]);
            put_sample(f, r[i]);
            peak = fmaxf(peak, fmaxf(fabsf(l[i]), fabsf(r[i])));
        }
    }
    fclose(f);
    printf("wrote %s (%d s, peak %.2f, pass %u of the score)\n", path, SECONDS, peak,
           bk_library_score_pass(lib, e, bk_library_player(lib, "game", "music")));
    bk_engine_free(e);
    bk_library_free(lib);
    return 0;
}
