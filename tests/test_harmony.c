/*
 * Tests for the harmony helpers: scales, chord qualities, diatonic
 * chords, voicings, chord tones and voice leading.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/harmony.h"

static int same(const int *a, const int *b, int n) {
    for (int i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static void show(const char *what, const int *a, int n) {
    printf("  %s:", what);
    for (int i = 0; i < n; i++) printf(" %d", a[i]);
    printf("\n");
}

#define CHECK_NOTES(got, n, ...)                                        \
    do {                                                                \
        const int want_[] = { __VA_ARGS__ };                            \
        int nw_ = (int)(sizeof(want_) / sizeof(want_[0]));              \
        int ok_ = (n) == nw_ && same((got), want_, nw_);                \
        CHECK(ok_, "%s: notes differ", #got);                           \
        if (!ok_) { show("got", (got), (n)); show("want", want_, nw_); } \
    } while (0)

/* Sum of |motion| from current to out. */
static double motion(const float *cur, const int *out, int n) {
    double m = 0.0;
    for (int i = 0; i < n; i++) m += fabs((double)out[i] - cur[i]);
    return m;
}

/* ── scales ───────────────────────────────────────────────────────── */

static void test_scales(void) {
    static const int expect[BK_SCALE_COUNT][7] = {
        { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 },
        { 0, 2, 3, 5, 7, 9, 10 }, { 0, 1, 3, 5, 7, 8, 10 },
        { 0, 2, 4, 6, 7, 9, 11 }, { 0, 2, 4, 5, 7, 9, 10 },
        { 0, 1, 3, 5, 6, 8, 10 }, { 0, 2, 3, 5, 7, 8, 11 },
        { 0, 2, 3, 5, 7, 9, 11 },
    };
    for (int s = 0; s < BK_SCALE_COUNT; s++) {
        CHECK(bk_scale_name((bk_scale)s) != NULL, "scale %d has a name", s);
        for (int d = 0; d < 7; d++)
            CHECK(bk_scale_interval((bk_scale)s, d) == expect[s][d],
                  "scale %d degree %d", s, d);
        /* every mode of the diatonic family and the minors span 7 notes */
        int c = 0;
        for (int n = 60; n < 72; n++) c += bk_scale_contains(0, (bk_scale)s, n);
        CHECK(c == 7, "scale %d contains 7 pitch classes, got %d", s, c);
    }
    CHECK(bk_scale_name(BK_SCALE_COUNT) == NULL, "name past count is NULL");
    CHECK(bk_scale_name((bk_scale)-1) == NULL, "negative name is NULL");
    CHECK(strcmp(bk_scale_name(BK_SCALE_HARMONIC_MINOR), "harmonic minor") == 0,
          "harmonic minor name");

    /* octave convention: C4 = 60 */
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, 0, 4) == 60, "C4 = 60");
    CHECK(bk_scale_note(9, BK_SCALE_MINOR, 0, 4) == 69, "A4 = 69");
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, 0, -1) == 0, "C-1 = 0");
    /* degree wrap and negatives */
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, 4, 4) == 67, "G4");
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, 7, 4) == 72, "degree 7 = C5");
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, 9, 4) == 76, "degree 9 = E5");
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, -1, 4) == 59, "degree -1 = B3");
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, -7, 4) == 48, "degree -7 = C3");
    CHECK(bk_scale_note(0, BK_SCALE_MAJOR, -8, 4) == 47, "degree -8 = B2");
    CHECK(bk_scale_note(2, BK_SCALE_DORIAN, 2, 3) == 53, "D dorian 3rd = F3");
    /* key wraps */
    CHECK(bk_scale_note(14, BK_SCALE_MAJOR, 0, 4) == 62, "key 14 = D");
    CHECK(bk_scale_note(-1, BK_SCALE_MAJOR, 0, 4) == 71, "key -1 = B");
    /* monotonic over a long degree range, all scales */
    for (int s = 0; s < BK_SCALE_COUNT; s++) {
        int ok = 1;
        for (int d = -30; d < 30; d++)
            if (bk_scale_note(5, (bk_scale)s, d + 1, 2) <= bk_scale_note(5, (bk_scale)s, d, 2))
                ok = 0;
        CHECK(ok, "scale %d rises with degree", s);
    }
    /* invalid scale falls back to major */
    CHECK(bk_scale_note(0, (bk_scale)99, 2, 4) == 64, "invalid scale = major");
    CHECK(bk_scale_note(0, (bk_scale)-3, 6, 4) == 71, "negative scale = major");

    /* contains */
    CHECK(bk_scale_contains(0, BK_SCALE_MAJOR, 61) == 0, "C# not in C major");
    CHECK(bk_scale_contains(7, BK_SCALE_MAJOR, 66) == 1, "F# in G major");
    CHECK(bk_scale_contains(0, BK_SCALE_MAJOR, -1) == 1, "B (negative note) in C major");

    /* quantize */
    CHECK(bk_scale_quantize(61.0f, 0, BK_SCALE_MAJOR) == 60, "C# → C (tie down)");
    CHECK(bk_scale_quantize(61.2f, 0, BK_SCALE_MAJOR) == 62, "61.2 → D");
    CHECK(bk_scale_quantize(60.4f, 0, BK_SCALE_MAJOR) == 60, "60.4 → C");
    CHECK(bk_scale_quantize(63.0f, 0, BK_SCALE_MAJOR) == 62, "D# → D (tie down)");
    CHECK(bk_scale_quantize(66.0f, 0, BK_SCALE_MAJOR) == 65, "F# → F (tie down)");
    CHECK(bk_scale_quantize(66.0f, 0, BK_SCALE_LYDIAN) == 66, "F# stays in lydian");
    CHECK(bk_scale_quantize(-0.9f, 0, BK_SCALE_MAJOR) == -1, "-0.9 → B-2 (-1)");
    CHECK(bk_scale_quantize(-1.6f, 0, BK_SCALE_MAJOR) == -1, "-1.6 → -1");
    /* harmonic minor's augmented second: A harmonic minor F(65) G#(68) */
    CHECK(bk_scale_quantize(66.4f, 9, BK_SCALE_HARMONIC_MINOR) == 65, "66.4 → F");
    CHECK(bk_scale_quantize(66.5f, 9, BK_SCALE_HARMONIC_MINOR) == 65, "66.5 tie → F");
    CHECK(bk_scale_quantize(66.6f, 9, BK_SCALE_HARMONIC_MINOR) == 68, "66.6 → G#");
    CHECK(bk_scale_quantize(NAN, 0, BK_SCALE_MAJOR) == 60, "NaN → 60");
    for (int s = 0; s < BK_SCALE_COUNT; s++) {
        int ok = 1;
        for (float x = 30.0f; x < 90.0f; x += 0.13f) {
            int q = bk_scale_quantize(x, 3, (bk_scale)s);
            if (!bk_scale_contains(3, (bk_scale)s, q) || fabsf((float)q - x) > 1.5f)
                ok = 0;
        }
        CHECK(ok, "scale %d quantize lands in scale, near the input", s);
    }
}

/* ── chord qualities ──────────────────────────────────────────────── */

static void test_qualities(void) {
    static const int expect[BK_CHORD_QUALITY_COUNT][6] = {
        /* n, intervals */
        { 3, 0, 4, 7 },          { 3, 0, 3, 7 },
        { 4, 0, 4, 7, 10 },      { 4, 0, 4, 7, 11 },
        { 4, 0, 3, 7, 10 },      { 3, 0, 3, 6 },
        { 4, 0, 3, 6, 10 },      { 4, 0, 3, 6, 9 },
        { 3, 0, 4, 8 },          { 3, 0, 2, 7 },
        { 3, 0, 5, 7 },          { 4, 0, 4, 7, 9 },
        { 4, 0, 3, 7, 9 },       { 4, 0, 4, 7, 14 },
        { 5, 0, 4, 7, 10, 14 },  { 5, 0, 4, 7, 11, 14 },
        { 5, 0, 3, 7, 10, 14 },  { 4, 0, 3, 7, 11 },
        { 4, 0, 4, 8, 11 },
    };
    for (int q = 0; q < BK_CHORD_QUALITY_COUNT; q++) {
        int out[8];
        int n = bk_chord_from_quality(50, (bk_chord_quality)q, out, 8);
        CHECK(n == expect[q][0] && n == bk_chord_quality_size((bk_chord_quality)q),
              "quality %d size %d", q, n);
        int ok = 1;
        for (int i = 0; i < n; i++) if (out[i] != 50 + expect[q][1 + i]) ok = 0;
        CHECK(ok, "quality %d intervals", q);
        const char *nm = bk_chord_quality_name((bk_chord_quality)q);
        CHECK(nm != NULL && nm[0] != '\0', "quality %d has a name", q);
    }
    CHECK(bk_chord_quality_name(BK_CHORD_QUALITY_COUNT) == NULL, "name past count");
    CHECK(bk_chord_quality_name(BK_CHORD_NONE) == NULL, "NONE has no name");
    CHECK(strcmp(bk_chord_quality_name(BK_CHORD_HALF_DIM), "m7b5") == 0, "m7b5");

    int out[8];
    /* max clamps */
    CHECK(bk_chord_from_quality(60, BK_CHORD_DOM9, out, 2) == 2, "max clamps");
    CHECK_NOTES(out, 2, 60, 64);
    CHECK(bk_chord_from_quality(60, BK_CHORD_MAJOR, out, 0) == 0, "max 0");
    CHECK(bk_chord_from_quality(60, BK_CHORD_MAJOR, NULL, 4) == 0, "NULL out");
    /* invalid enum = major triad */
    int n = bk_chord_from_quality(60, (bk_chord_quality)77, out, 8);
    CHECK_NOTES(out, n, 60, 64, 67);
    n = bk_chord_from_quality(60, BK_CHORD_NONE, out, 8);
    CHECK_NOTES(out, n, 60, 64, 67);
}

/* ── diatonic chords ──────────────────────────────────────────────── */

static void test_diatonic(void) {
    int out[8], n;
    /* C major, octave 4 */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 3, 4, out, 8);
    CHECK_NOTES(out, n, 60, 64, 67);                      /* C E G */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 1, 3, 4, out, 8);
    CHECK_NOTES(out, n, 62, 65, 69);                      /* ii: D F A */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 4, 4, 4, out, 8);
    CHECK_NOTES(out, n, 67, 71, 74, 77);                  /* V7: G B D F */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 6, 3, 4, out, 8);
    CHECK_NOTES(out, n, 71, 74, 77);                      /* vii°: B D F */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 5, 4, out, 8);
    CHECK_NOTES(out, n, 60, 64, 67, 71, 74);              /* Cmaj9 */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 7, 4, out, 8);
    CHECK_NOTES(out, n, 60, 64, 67, 71, 74, 77, 81);      /* 13th: every note */
    /* degree wrap: degree 8 = ii an octave up; -3 = V an octave down */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 8, 3, 4, out, 8);
    CHECK_NOTES(out, n, 74, 77, 81);
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, -3, 3, 4, out, 8);
    CHECK_NOTES(out, n, 55, 59, 62);
    /* A minor: i = A C E, iv = D F A, v = E G B; harmonic V = E G# B */
    n = bk_chord_diatonic(9, BK_SCALE_MINOR, 0, 3, 3, out, 8);
    CHECK_NOTES(out, n, 57, 60, 64);
    n = bk_chord_diatonic(9, BK_SCALE_MINOR, 3, 3, 3, out, 8);
    CHECK_NOTES(out, n, 62, 65, 69);
    n = bk_chord_diatonic(9, BK_SCALE_MINOR, 4, 3, 3, out, 8);
    CHECK_NOTES(out, n, 64, 67, 71);
    n = bk_chord_diatonic(9, BK_SCALE_HARMONIC_MINOR, 4, 4, 3, out, 8);
    CHECK_NOTES(out, n, 64, 68, 71, 74);                  /* E7 */
    n = bk_chord_diatonic(9, BK_SCALE_HARMONIC_MINOR, 6, 4, 3, out, 8);
    CHECK_NOTES(out, n, 68, 71, 74, 77);                  /* G#dim7 */
    /* size clamps and max */
    CHECK(bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 0, 4, out, 8) == 1, "size 0 → 1");
    CHECK(bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 12, 4, out, 8) == 7, "size 12 → 7");
    CHECK(bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 4, 4, out, 3) == 3, "max clamps");
    CHECK(bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 4, 4, NULL, 3) == 0, "NULL out");

    /* qualities */
    static const bk_chord_quality maj3[7] = {
        BK_CHORD_MAJOR, BK_CHORD_MINOR, BK_CHORD_MINOR, BK_CHORD_MAJOR,
        BK_CHORD_MAJOR, BK_CHORD_MINOR, BK_CHORD_DIM };
    static const bk_chord_quality maj4[7] = {
        BK_CHORD_MAJ7, BK_CHORD_MIN7, BK_CHORD_MIN7, BK_CHORD_MAJ7,
        BK_CHORD_DOM7, BK_CHORD_MIN7, BK_CHORD_HALF_DIM };
    static const bk_chord_quality hmin3[7] = {
        BK_CHORD_MINOR, BK_CHORD_DIM, BK_CHORD_AUG, BK_CHORD_MINOR,
        BK_CHORD_MAJOR, BK_CHORD_MAJOR, BK_CHORD_DIM };
    static const bk_chord_quality hmin4[7] = {
        BK_CHORD_MIN_MAJ7, BK_CHORD_HALF_DIM, BK_CHORD_AUG_MAJ7, BK_CHORD_MIN7,
        BK_CHORD_DOM7, BK_CHORD_MAJ7, BK_CHORD_DIM7 };
    for (int d = 0; d < 7; d++) {
        CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, d, 3) == maj3[d], "major triad %d", d);
        CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, d, 4) == maj4[d], "major 7th %d", d);
        CHECK(bk_chord_diatonic_quality(BK_SCALE_HARMONIC_MINOR, d, 3) == hmin3[d],
              "harmonic minor triad %d", d);
        CHECK(bk_chord_diatonic_quality(BK_SCALE_HARMONIC_MINOR, d, 4) == hmin4[d],
              "harmonic minor 7th %d", d);
        /* natural minor = major rotated by 5 degrees (relative minor) */
        CHECK(bk_chord_diatonic_quality(BK_SCALE_MINOR, d, 4) ==
              bk_chord_diatonic_quality(BK_SCALE_MAJOR, d + 5, 4), "minor 7th %d", d);
        /* every 7-note scale's triads and sevenths are known qualities */
        for (int s = 0; s < BK_SCALE_COUNT; s++) {
            CHECK(bk_chord_diatonic_quality((bk_scale)s, d, 3) != BK_CHORD_NONE,
                  "scale %d triad %d known", s, d);
            CHECK(bk_chord_diatonic_quality((bk_scale)s, d, 4) != BK_CHORD_NONE,
                  "scale %d seventh %d known", s, d);
        }
    }
    CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, 4, 5) == BK_CHORD_DOM9, "V9");
    CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, 1, 5) == BK_CHORD_MIN9, "ii9");
    CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, 0, 5) == BK_CHORD_MAJ9, "Imaj9");
    CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, 2, 5) == BK_CHORD_NONE, "iii m7b9 unknown");
    CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, 0, 2) == BK_CHORD_NONE, "dyad unknown");
    CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, 9, 3) == BK_CHORD_MINOR, "degree 9 = iii");
    CHECK(bk_chord_diatonic_quality(BK_SCALE_MAJOR, -1, 3) == BK_CHORD_DIM, "degree -1 = vii");
}

/* ── voicings ─────────────────────────────────────────────────────── */

static void test_voicings(void) {
    const int c_maj[3] = { 48, 52, 55 };        /* C3 E3 G3 */
    const int c_maj7[4] = { 48, 52, 55, 59 };   /* C3 E3 G3 B3 */
    const int shuffled[4] = { 59, 48, 55, 52 };
    int out[BK_HARMONY_MAX_NOTES + 1], n;

    for (int v = 0; v < BK_VOICING_COUNT; v++)
        CHECK(bk_voicing_name((bk_voicing)v) != NULL, "voicing %d name", v);
    CHECK(bk_voicing_name(BK_VOICING_COUNT) == NULL, "voicing name past count");

    /* close and inversions */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, 0, out, 8);
    CHECK_NOTES(out, n, 48, 52, 55);
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, 1, out, 8);
    CHECK_NOTES(out, n, 52, 55, 60);            /* E G C */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, 2, out, 8);
    CHECK_NOTES(out, n, 55, 60, 64);            /* G C E */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, 3, out, 8);
    CHECK_NOTES(out, n, 60, 64, 67);            /* octave up */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, 4, out, 8);
    CHECK_NOTES(out, n, 64, 67, 72);
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, -1, out, 8);
    CHECK_NOTES(out, n, 43, 48, 52);            /* G2 C3 E3 */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, -4, out, 8);
    CHECK_NOTES(out, n, 31, 36, 40);
    n = bk_chord_voice(c_maj7, 4, BK_VOICING_CLOSE, 3, out, 8);
    CHECK_NOTES(out, n, 59, 60, 64, 67);        /* third inversion: B C E G */
    n = bk_chord_voice(shuffled, 4, BK_VOICING_CLOSE, 0, out, 8);
    CHECK_NOTES(out, n, 48, 52, 55, 59);        /* input order doesn't matter */
    /* a ninth keeps its 9th above the octave */
    {
        const int c9[5] = { 48, 52, 55, 58, 62 };
        n = bk_chord_voice(c9, 5, BK_VOICING_CLOSE, 1, out, 8);
        CHECK_NOTES(out, n, 52, 55, 58, 60, 62);
    }

    /* spread: 1 5 3+8va 1+2·8va */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_SPREAD, 0, out, 8);
    CHECK_NOTES(out, n, 48, 55, 64, 72);
    n = bk_chord_voice(c_maj7, 4, BK_VOICING_SPREAD, 0, out, 8);
    CHECK_NOTES(out, n, 48, 55, 64, 71, 72);
    n = bk_chord_voice(c_maj, 3, BK_VOICING_SPREAD, 1, out, 8);
    CHECK_NOTES(out, n, 52, 60, 67, 76);        /* E bass */
    /* wide: 1-8va 5-8va then 3 5 */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_WIDE, 0, out, 8);
    CHECK_NOTES(out, n, 36, 43, 52, 55);
    n = bk_chord_voice(c_maj7, 4, BK_VOICING_WIDE, 0, out, 8);
    CHECK_NOTES(out, n, 36, 43, 52, 55, 59);
    /* drop 2 / drop 3 */
    n = bk_chord_voice(c_maj7, 4, BK_VOICING_DROP2, 0, out, 8);
    CHECK_NOTES(out, n, 43, 48, 52, 59);        /* G2 C3 E3 B3 */
    n = bk_chord_voice(c_maj7, 4, BK_VOICING_DROP3, 0, out, 8);
    CHECK_NOTES(out, n, 40, 48, 55, 59);        /* E2 C3 G3 B3 */
    n = bk_chord_voice(c_maj7, 4, BK_VOICING_DROP2, 1, out, 8);
    CHECK_NOTES(out, n, 47, 52, 55, 60);        /* drop 2 of E G B C: B2 E G C */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_DROP2, 0, out, 8);
    CHECK_NOTES(out, n, 40, 48, 55);            /* E2 C3 G3 */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_DROP3, 0, out, 8);
    CHECK_NOTES(out, n, 48, 52, 55);            /* too few notes: close */

    /* small chords and bounds */
    {
        const int one = 60, two[2] = { 60, 67 };
        n = bk_chord_voice(&one, 1, BK_VOICING_SPREAD, 0, out, 8);
        CHECK_NOTES(out, n, 60, 84);
        n = bk_chord_voice(&one, 1, BK_VOICING_WIDE, 0, out, 8);
        CHECK_NOTES(out, n, 48, 60);
        n = bk_chord_voice(two, 2, BK_VOICING_SPREAD, 0, out, 8);
        CHECK_NOTES(out, n, 60, 79, 84);
        n = bk_chord_voice(two, 2, BK_VOICING_DROP2, 1, out, 8);
        CHECK_NOTES(out, n, 67, 72);
    }
    n = bk_chord_voice(c_maj7, 4, BK_VOICING_SPREAD, 0, out, 3);
    CHECK_NOTES(out, n, 48, 55, 64);            /* lowest `max` notes */
    CHECK(bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, 0, out, 0) == 0, "max 0");
    CHECK(bk_chord_voice(NULL, 3, BK_VOICING_CLOSE, 0, out, 8) == 0, "NULL notes");
    CHECK(bk_chord_voice(c_maj, 0, BK_VOICING_CLOSE, 0, out, 8) == 0, "n 0");
    n = bk_chord_voice(c_maj, 3, (bk_voicing)42, 0, out, 8);
    CHECK_NOTES(out, n, 48, 52, 55);            /* invalid = close */
    n = bk_chord_voice(c_maj, 3, BK_VOICING_CLOSE, 1000000, out, 8);
    CHECK(n == 3 && out[0] < out[1] && out[1] < out[2], "huge inversion is sane");
    {
        int big[20];
        for (int i = 0; i < 20; i++) big[i] = 40 + i;
        n = bk_chord_voice(big, 20, BK_VOICING_WIDE, 0, out, BK_HARMONY_MAX_NOTES + 1);
        CHECK(n == BK_HARMONY_MAX_NOTES + 1, "oversized chord truncated, got %d", n);
    }
    /* every voicing is sorted and keeps the chord's pitch classes */
    for (int v = 0; v < BK_VOICING_COUNT; v++)
        for (int inv = -5; inv <= 5; inv++) {
            n = bk_chord_voice(c_maj7, 4, (bk_voicing)v, inv, out, 8);
            int ok = n >= 4;
            for (int i = 1; i < n; i++) if (out[i] < out[i - 1]) ok = 0;
            for (int i = 0; i < n; i++) {
                int pc = ((out[i] % 12) + 12) % 12;
                if (pc != 0 && pc != 4 && pc != 7 && pc != 11) ok = 0;
            }
            CHECK(ok, "voicing %d inversion %d sorted, in chord", v, inv);
        }
}

/* ── chord tones (arpeggiator) ────────────────────────────────────── */

static void test_chord_tone(void) {
    const int c_maj[3] = { 67, 60, 64 };
    const int expect[7] = { 55, 60, 64, 67, 72, 76, 79 };
    for (int k = -1; k <= 5; k++)
        CHECK(bk_chord_tone(c_maj, 3, k) == expect[k + 1], "tone %d", k);
    CHECK(bk_chord_tone(c_maj, 3, -3) == 48, "tone -3");
    CHECK(bk_chord_tone(c_maj, 3, -4) == 43, "tone -4");
    /* a ninth repeats every two octaves so the run keeps rising */
    const int c9[5] = { 48, 52, 55, 58, 62 };
    int ok = 1;
    for (int k = -12; k < 12; k++)
        if (bk_chord_tone(c9, 5, k + 1) <= bk_chord_tone(c9, 5, k)) ok = 0;
    CHECK(ok, "ninth arpeggio rises");
    CHECK(bk_chord_tone(c9, 5, 5) == 72, "ninth repeats two octaves up");
    CHECK(bk_chord_tone(NULL, 3, 0) == 0 && bk_chord_tone(c_maj, 0, 0) == 0, "bounds");
}

/* ── voice leading ────────────────────────────────────────────────── */

static void test_voice_lead(void) {
    int out[BK_HARMONY_MAX_NOTES + 4];

    /* nearest: C E G → F major keeps C, moves E→F, G→A */
    {
        const float cur[3] = { 60, 64, 67 };
        const int f[3] = { 65, 69, 72 };
        CHECK(bk_voice_lead_nearest(cur, 3, f, 3, out) == 3, "count");
        CHECK_NOTES(out, 3, 60, 65, 69);
        /* → G major: C→B, E→D, G stays */
        const int g[3] = { 55, 59, 62 };
        bk_voice_lead_nearest(cur, 3, g, 3, out);
        CHECK_NOTES(out, 3, 59, 62, 67);
        /* → A minor: C, E hold, G→A */
        const int am[3] = { 57, 60, 64 };
        bk_voice_lead_nearest(cur, 3, am, 3, out);
        CHECK_NOTES(out, 3, 60, 64, 69);
    }
    /* ii–V–I with sevenths from the header example */
    {
        int chord[4], notes[4];
        float v[4];
        bk_chord_diatonic(0, BK_SCALE_MAJOR, 1, 4, 3, chord, 4);
        bk_chord_voice(chord, 4, BK_VOICING_CLOSE, 0, notes, 4);
        CHECK_NOTES(notes, 4, 50, 53, 57, 60);              /* D3 F3 A3 C4 */
        for (int i = 0; i < 4; i++) v[i] = (float)notes[i];
        bk_chord_diatonic(0, BK_SCALE_MAJOR, 4, 4, 3, chord, 4);
        bk_voice_lead_nearest(v, 4, chord, 4, notes);
        CHECK_NOTES(notes, 4, 50, 53, 55, 59);              /* D3 F3 G3 B3 */
        for (int i = 0; i < 4; i++) v[i] = (float)notes[i];
        bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 4, 3, chord, 4);
        bk_voice_lead_nearest(v, 4, chord, 4, notes);
        CHECK_NOTES(notes, 4, 48, 52, 55, 59);              /* C3 E3 G3 B3 */
    }
    /* fractional current (mid-glide) */
    {
        const float cur[3] = { 60.4f, 63.6f, 67.2f };
        const int f[3] = { 65, 69, 72 };
        bk_voice_lead_nearest(cur, 3, f, 3, out);
        CHECK_NOTES(out, 3, 60, 65, 69);
    }
    /* more voices than tones: all tones covered, extra doubles nearest */
    {
        const float cur[4] = { 48, 60, 64, 67 };
        const int g[3] = { 55, 59, 62 };
        bk_voice_lead_nearest(cur, 4, g, 3, out);
        CHECK_NOTES(out, 4, 47, 59, 62, 67);
        const int fifth[2] = { 60, 67 };   /* power chord */
        bk_voice_lead_nearest(cur, 4, fifth, 2, out);
        CHECK_NOTES(out, 4, 48, 60, 67, 67);
    }
    /* fewer voices than tones: each voice its own tone, least motion */
    {
        const float cur[2] = { 60, 67 };
        const int g7[4] = { 55, 59, 62, 65 };
        bk_voice_lead_nearest(cur, 2, g7, 4, out);
        CHECK_NOTES(out, 2, 59, 67);
    }
    /* duplicate pitch classes in the chord collapse */
    {
        const float cur[3] = { 60, 64, 67 };
        const int f[5] = { 53, 65, 69, 72, 77 };
        bk_voice_lead_nearest(cur, 3, f, 5, out);
        CHECK_NOTES(out, 3, 60, 65, 69);
    }

    /* exact targets: assignment with least total motion */
    {
        const float cur[3] = { 60, 64, 67 };
        const int f64[3] = { 72, 65, 69 };   /* F second inversion C F A, unsorted */
        const int t[3] = { 60, 65, 69 };
        bk_voice_lead(cur, 3, f64, 3, out);
        CHECK_NOTES(out, 3, 72, 65, 69);     /* forced: C must go up to C5 */
        bk_voice_lead(cur, 3, t, 3, out);
        CHECK_NOTES(out, 3, 60, 65, 69);
        CHECK(motion(cur, out, 3) == 3.0, "motion 3");
        /* crossing voices get untangled */
        const float cur2[2] = { 70, 50 };
        const int t2[2] = { 52, 72 };
        bk_voice_lead(cur2, 2, t2, 2, out);
        CHECK_NOTES(out, 2, 72, 52);
        /* more voices: extra voice doubles the nearest target */
        const float cur3[4] = { 40, 60, 64, 67 };
        bk_voice_lead(cur3, 4, t, 3, out);
        CHECK_NOTES(out, 4, 60, 60, 65, 69);
        /* fewer voices */
        const float cur4[1] = { 66 };
        bk_voice_lead(cur4, 1, t, 3, out);
        CHECK_NOTES(out, 1, 65);
    }
    /* optimality against brute force over all assignments (equal sizes) */
    {
        uint32_t seed = 12345;
        int fails = 0;
        for (int trial = 0; trial < 200; trial++) {
            float cur[5];
            int t[5];
            for (int i = 0; i < 5; i++) {
                seed = seed * 1664525u + 1013904223u;
                cur[i] = 40.0f + (float)(seed >> 8) / (float)(1u << 24) * 40.0f;
                seed = seed * 1664525u + 1013904223u;
                t[i] = 40 + (int)((seed >> 8) % 40u);
            }
            bk_voice_lead(cur, 5, t, 5, out);
            double got = motion(cur, out, 5);
            /* brute force over 5! permutations */
            double best = 1e9;
            for (int a = 0; a < 120; a++) {
                int perm[5], used[5] = { 0 }, r = a;
                for (int i = 0; i < 5; i++) {
                    int k = r % (5 - i), c = 0;
                    r /= 5 - i;
                    /* pick the k-th unused index */
                    for (int j = 0; j < 5; j++) {
                        if (used[j]) continue;
                        if (c == k) { perm[i] = j; used[j] = 1; break; }
                        c++;
                    }
                }
                double m = 0.0;
                for (int i = 0; i < 5; i++) m += fabs((double)t[perm[i]] - cur[i]);
                if (m < best) best = m;
            }
            /* the result must be a permutation of t with minimal motion */
            int used[5] = { 0 }, perm_ok = 1;
            for (int i = 0; i < 5; i++) {
                int f = 0;
                for (int j = 0; j < 5; j++)
                    if (!used[j] && t[j] == out[i]) { used[j] = 1; f = 1; break; }
                if (!f) perm_ok = 0;
            }
            if (!perm_ok || got > best + 1e-3) fails++;
        }
        CHECK(fails == 0, "voice_lead optimal vs brute force, %d fails", fails);
    }

    /* bounds */
    {
        const float cur[3] = { 60.4f, 64, 67 };
        const int t[3] = { 65, 69, 72 };
        CHECK(bk_voice_lead(NULL, 3, t, 3, out) == 0, "NULL current");
        CHECK(bk_voice_lead(cur, 3, t, 3, NULL) == 0, "NULL out");
        CHECK(bk_voice_lead(cur, 0, t, 3, out) == 0, "no voices");
        CHECK(bk_voice_lead(cur, 3, NULL, 3, out) == 3, "no target holds");
        CHECK_NOTES(out, 3, 60, 64, 67);
        CHECK(bk_voice_lead_nearest(cur, 3, t, 0, out) == 3, "empty chord holds");
        CHECK_NOTES(out, 3, 60, 64, 67);
        float many[20];
        for (int i = 0; i < 20; i++) many[i] = 40.0f + 2.0f * (float)i;
        CHECK(bk_voice_lead_nearest(many, 20, t, 3, out) == 20, "20 voices");
        int ok = 1;
        for (int i = 0; i < BK_HARMONY_MAX_NOTES; i++) {
            int pc = out[i] % 12;
            if (pc != 5 && pc != 9 && pc != 0) ok = 0;
        }
        for (int i = BK_HARMONY_MAX_NOTES; i < 20; i++)
            if (out[i] != (int)many[i]) ok = 0;
        CHECK(ok, "first 16 voices led, the rest hold");
        const float bad[2] = { NAN, INFINITY };
        bk_voice_lead_nearest(bad, 2, t, 3, out);
        CHECK(out[0] > -200000 && out[0] < 200000 &&
              out[1] > -200000 && out[1] < 200000, "non-finite input survives");
        int nine[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
        CHECK(bk_voice_lead(cur, 3, nine, 9, out) == 3, "9 targets (8 used)");
    }
}

void test_harmony(void) {
    test_scales();
    test_qualities();
    test_diatonic();
    test_voicings();
    test_chord_tone();
    test_voice_lead();
}
