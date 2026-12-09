/*
 * Composition tests: Markov chains, motifs and forms.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

static void test_markov(void) {
    bk_markov m;
    CHECK(bk_markov_init(&m, 0) == BK_ERR_ARGUMENT && bk_markov_init(&m, 33) == BK_ERR_ARGUMENT, "bad sizes");
    bk_markov_harmony(&m);
    CHECK(m.n == 7, "seven degrees");
    int walk[1000];
    CHECK(bk_markov_walk(&m, 0, 1000, -1, walk, 7) == 1000, "a long free walk");
    int from_v = 0, v_to_i = 0, bad = 0;
    for (int i = 1; i < 1000; i++) {
        bad += !(m.w[walk[i - 1]][walk[i]] > 0.0f);
        if (walk[i - 1] == 4) { from_v++; v_to_i += walk[i] == 0; }
    }
    CHECK(bad == 0, "only moves with weight");
    float share = (float)v_to_i / (float)from_v;
    CHECK(from_v > 50 && fabsf(share - 3.0f / 7.0f) < 0.12f, "V goes to I by its weight: %g of %d", share, from_v);
    int again[1000];
    bk_markov_walk(&m, 0, 1000, -1, again, 7);
    CHECK(memcmp(walk, again, sizeof(walk)) == 0, "repeatable");

    int ok = 1;
    for (uint32_t seed = 1; seed <= 200; seed++) {
        int w[8];
        if (bk_markov_walk(&m, 0, 8, 4, w, seed) != 8) { ok = 0; break; }
        ok &= w[0] == 0 && w[7] == 4;
        for (int i = 1; i < 8; i++) ok &= m.w[w[i - 1]][w[i]] > 0.0f;
    }
    CHECK(ok, "walks told to end on V do, by valid moves");

    bk_markov two;
    bk_markov_init(&two, 2);
    bk_markov_set(&two, 0, 1, 1.0f);
    bk_markov_set(&two, 1, 0, 1.0f);
    int w[5];
    CHECK(bk_markov_walk(&two, 0, 4, 0, w, 1) == 0 && bk_markov_walk(&two, 0, 5, 0, w, 1) == 5 && w[4] == 0,
          "an impossible ending is refused; a possible one found");
    bk_markov dead;
    bk_markov_init(&dead, 3);
    uint32_t rng = 5;
    CHECK(bk_markov_next(&dead, 1, &rng) == -1 && bk_markov_walk(&dead, 0, 3, -1, w, 1) == 0, "dead ends");
    int example[4] = { 0, 1, 2, 0 };
    bk_markov_learn(&dead, example, 4, 1.0f);
    CHECK(bk_markov_next(&dead, 0, &rng) == 1 && bk_markov_next(&dead, 1, &rng) == 2, "learned from an example");
}

static int same_motif(const bk_motif *a, const bk_motif *b) {
    if (a->n != b->n || fabs(a->length - b->length) > 1e-9) return 0;
    for (int i = 0; i < a->n; i++)
        if (fabs(a->notes[i].start - b->notes[i].start) > 1e-9 || a->notes[i].degree != b->notes[i].degree) return 0;
    return 1;
}

static void test_generate(void) {
    int ok = 1, leaps = 0, recovered = 0;
    for (uint32_t seed = 1; seed <= 300; seed++) {
        bk_motif m;
        if (bk_motif_generate(&m, 8.0, 0.5, 7, -3, 7, 0.3f, seed) != BK_OK) { ok = 0; break; }
        ok &= m.n == 7 && m.notes[0].start == 0.0 && m.length == 8.0;
        double t = 0.0;
        for (int i = 0; i < m.n; i++) {
            ok &= fabs(m.notes[i].start - t) < 1e-9 && m.notes[i].degree >= -3 && m.notes[i].degree <= 7;
            t += m.notes[i].length;
            if (i >= 1) {
                int mv = m.notes[i].degree - m.notes[i - 1].degree;
                if (abs(mv) >= 3 && i + 1 < m.n) {
                    leaps++;
                    int back = m.notes[i + 1].degree - m.notes[i].degree;
                    recovered += back != 0 && (back > 0) != (mv > 0);
                }
            }
        }
        ok &= fabs(t - 8.0) < 1e-9;
    }
    CHECK(ok, "generated motifs: notes in order, contiguous, in range");
    CHECK(leaps > 100 && recovered > 0.9 * leaps, "leaps turn back by step: %d of %d", recovered, leaps);
    bk_motif a, b;
    bk_motif_generate(&a, 4.0, 0.25, 6, -2, 5, 0.2f, 9);
    bk_motif_generate(&b, 4.0, 0.25, 6, -2, 5, 0.2f, 9);
    CHECK(same_motif(&a, &b), "repeatable");
    CHECK(bk_motif_generate(&a, 0.0, 0.5, 3, 0, 4, 0.2f, 1) == BK_ERR_ARGUMENT &&
          bk_motif_generate(&a, 4.0, 0.5, 3, 4, 0, 0.2f, 1) == BK_ERR_ARGUMENT, "bad arguments");
}

static void test_variations(void) {
    bk_motif m;
    bk_motif_init(&m, 4.0);
    bk_motif_add(&m, 0.0, 1.0, 0, 1.0f);
    bk_motif_add(&m, 2.0, 2.0, 4, 0.8f);
    bk_motif_add(&m, 1.0, 1.0, 2, 0.8f);   /* out of order: sorted in */
    CHECK(m.n == 3 && m.notes[1].degree == 2 && m.notes[2].degree == 4, "kept in time order");
    bk_motif x = m;
    bk_motif_transpose(&x, 3);
    CHECK(x.notes[0].degree == 3 && x.notes[2].degree == 7, "transpose");
    x = m;
    bk_motif_invert(&x);
    CHECK(x.notes[0].degree == 0 && x.notes[1].degree == -2 && x.notes[2].degree == -4, "invert around the first");
    x = m;
    bk_motif_retrograde(&x);
    CHECK(x.notes[0].degree == 4 && x.notes[0].start == 0.0 && x.notes[2].degree == 0 && x.notes[2].start == 3.0,
          "retrograde");
    bk_motif_retrograde(&x);
    CHECK(same_motif(&x, &m), "retrograde twice is the original");
    x = m;
    bk_motif_stretch(&x, 2.0);
    CHECK(x.length == 8.0 && x.notes[2].start == 4.0 && x.notes[2].length == 4.0, "augment");
    x = m;
    bk_motif_fragment(&x, 1.0, 3.0);
    CHECK(x.n == 2 && x.length == 2.0 && x.notes[0].degree == 2 && x.notes[1].start == 1.0 && x.notes[1].length == 1.0,
          "fragment: cut to fit");
    x = m;
    bk_motif_end_on(&x, 0);
    CHECK(x.notes[2].degree == 7, "ends on the nearest tonic: %d", x.notes[2].degree);
    bk_motif_end_on(&x, 4);
    CHECK(x.notes[2].degree == 4, "or the dominant");
    x = m;
    bk_motif_append(&x, &x);
    CHECK(x.n == 6 && x.length == 8.0 && x.notes[3].start == 4.0 && x.notes[5].degree == 4, "append (even itself)");

    bk_motif g, g2;
    bk_motif_generate(&g, 8.0, 0.5, 8, -3, 7, 0.2f, 4);
    g2 = g;
    bk_motif_mutate(&g2, 0.5f, 11);
    bk_motif g3 = g;
    bk_motif_mutate(&g3, 0.5f, 11);
    CHECK(same_motif(&g2, &g3) && !same_motif(&g, &g2), "mutation: repeatable, and changes something");
    CHECK(g2.notes[0].degree == g.notes[0].degree && g2.notes[0].start == 0.0, "the first note stays");
    double t = 0.0;
    for (int i = 0; i < g2.n; i++) t += g2.notes[i].length;
    CHECK(fabs(t - 8.0) < 1e-9, "splits and joins keep the rhythm's span");
}

static void test_seq_motif(void) {
    bk_sequence *s = bk_sequence_new(8.0);
    bk_motif m;
    bk_motif_init(&m, 2.0);
    bk_motif_add(&m, 0.0, 0.5, 0, 1.0f);    /* C, on a beat */
    bk_motif_add(&m, 0.5, 0.5, 3, 1.0f);    /* F, between beats */
    bk_motif_add(&m, 1.0, 1.0, 7, 0.5f);    /* C5, on a beat */
    bk_motif_place at = { 0, BK_SCALE_MAJOR, 4, 0.0, 3, 0.8f, 1.0f, 0 };
    bk_seq_motif(s, &m, &at);
    const bk_seq_note *n = bk_sequence_notes_const(s);
    CHECK(bk_sequence_num_notes(s) == 3 && n[0].key == 60.0f && n[1].key == 65.0f && n[2].key == 72.0f &&
          n[0].target == 3 && fabsf(n[2].velocity - 0.4f) < 1e-6f, "degrees to notes");
    bk_sequence_clear(s);
    bk_harmony g = { 0, BK_SCALE_MAJOR, { 55, 59, 62 }, 3 };   /* G major */
    bk_sequence_add_harmony(s, 0.0, &g);
    at.fit = 1;
    at.start = 2.0;
    bk_seq_motif(s, &m, &at);
    n = bk_sequence_notes_const(s);
    CHECK(n[0].key == 59.0f && n[1].key == 65.0f && n[2].key == 71.0f,
          "fit: on-beat notes move to the chord (%g %g %g)", n[0].key, n[1].key, n[2].key);
    /* a rising line stays rising over a chord it mostly isn't in */
    bk_sequence_clear(s);
    bk_harmony c = { 0, BK_SCALE_MAJOR, { 60, 64, 67 }, 3 };
    bk_sequence_add_harmony(s, 0.0, &c);
    bk_motif up;
    bk_motif_init(&up, 5.0);
    for (int i = 0; i < 5; i++) bk_motif_add(&up, (double)i, 1.0, i, 0.8f);   /* C D E F G, on beats */
    at.start = 0.0;
    bk_seq_motif(s, &up, &at);
    n = bk_sequence_notes_const(s);
    int rising = 1;
    for (int i = 1; i < bk_sequence_num_notes(s); i++) rising &= n[i].key >= n[i - 1].key;
    rising &= n[4].key > n[0].key;
    CHECK(rising && bk_sequence_num_notes(s) == 5, "fit keeps the contour (or holds): %g %g %g %g %g", n[0].key, n[1].key,
          n[2].key, n[3].key, n[4].key);
    bk_sequence_free(s);
}

static int keys_in(const bk_sequence *s, double from, double to, float *keys, int max) {
    const bk_seq_note *n = bk_sequence_notes_const(s);
    int k = 0;
    for (int i = 0; i < bk_sequence_num_notes(s); i++)
        if (n[i].start >= from - 1e-9 && n[i].start < to - 1e-9 && k < max) keys[k++] = n[i].key;
    return k;
}

static void test_form(void) {
    bk_motif a;
    bk_motif_generate(&a, 4.0, 0.5, 6, -2, 6, 0.2f, 21);
    bk_sequence *s = bk_sequence_new(32.0);
    bk_motif_place at = { 0, BK_SCALE_MAJOR, 4, 0.0, 0, 1.0f, 1.0f, 0 };
    bk_form_place fp = { at, 4.0, 0.8f, 1 };
    CHECK(bk_seq_form(s, "AA'B-A''A'", &a, 1, &fp, 5) == BK_OK, "form plays");
    float k[6][16];
    int c[6];
    for (int i = 0; i < 6; i++) c[i] = keys_in(s, 4.0 * i, 4.0 * (i + 1), k[i], 16);
    CHECK(c[0] == a.n && c[3] == 0, "A as given; a rest is silent");
    CHECK(c[1] == c[5] && memcmp(k[1], k[5], sizeof(float) * (size_t)(c[1] - 1)) == 0,
          "A' is the same each time (but for the closing cadence)");
    int differs = c[1] != c[0] || memcmp(k[0], k[1], sizeof(float) * (size_t)c[0]) != 0;
    int b_differs = c[2] != c[0] || memcmp(k[0], k[2], sizeof(float) * (size_t)c[0]) != 0;
    CHECK(differs && b_differs, "A' and B differ from A");
    CHECK(((int)k[5][c[5] - 1] % 12) == 0, "the last section ends on the tonic");
    /* a shorter motif repeats to fill its section */
    bk_sequence_clear(s);
    bk_motif half = a;
    bk_motif_fragment(&half, 0.0, 2.0);
    fp.section = 8.0;
    fp.cadence = 0;
    bk_seq_form(s, "A", &half, 1, &fp, 5);
    CHECK(bk_sequence_num_notes(s) == 4 * half.n, "repeated to fill: %d", bk_sequence_num_notes(s));
    CHECK(bk_seq_form(s, "Ab", &a, 1, &fp, 5) == BK_ERR_ARGUMENT && bk_seq_form(s, "'A", &a, 1, &fp, 5) == BK_ERR_ARGUMENT,
          "bad forms refused");
    bk_sequence_free(s);
}

void test_motif(void) {
    test_markov();
    test_generate();
    test_variations();
    test_seq_motif();
    test_form();
}
