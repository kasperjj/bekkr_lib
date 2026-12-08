/*
 * Tests for the modulation sources: lfo, random_lfo, step_sequencer,
 * pitch_sequencer, noise_walk, gusts, lorenz, tides.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/lfo.h"
#include "bekkr/random_lfo.h"
#include "bekkr/step_sequencer.h"
#include "bekkr/pitch_sequencer.h"
#include "bekkr/noise_walk.h"
#include "bekkr/gusts.h"
#include "bekkr/lorenz.h"
#include "bekkr/tides.h"

#define SR 48000.0f
#define SYNC_1_4  10   /* sync index of a quarter note */
#define SYNC_1_16 15

static int count_rising_zero(const float *x, int n) {
    int c = 0;
    for (int i = 1; i < n; i++) if (x[i - 1] < 0.0f && x[i] >= 0.0f) c++;
    return c;
}

/* ── lfo ──────────────────────────────────────────────────────────── */

static void test_lfo(void) {
    bk_lfo l;
    CHECK(bk_lfo_init(&l, SR) == BK_OK, "lfo init");
    CHECK(bk_lfo_init(NULL, SR) == BK_ERR_ARGUMENT, "lfo null");

    int n = (int)(5 * SR);
    float *a = malloc(sizeof(float) * (size_t)n), *q = malloc(sizeof(float) * (size_t)n);

    /* Free rate: 2 Hz → 10 cycles in 5 s; sine starts at 0 rising. */
    bk_lfo_set_param(&l, BK_LFO_RATE, 2.0f);
    bk_lfo_reset(&l);
    bk_lfo_process(&l, a, q, n);
    int zc = count_rising_zero(a, n);
    CHECK(zc >= 9 && zc <= 10, "lfo 2 Hz: %d cycles in 5 s", zc);
    CHECK(fabsf(a[0]) < 1e-6f && a[100] > 0.0f, "lfo sine starts at 0 rising");
    /* Quadrature of a sine is a quarter cycle later: q(t) = sin(2π(f t + 1/4)) = cos. */
    float maxerr = 0.0f;
    for (int i = 0; i < n; i += 97) {
        float want = (float)cos(6.283185307179586 * 2.0 * i / SR);
        maxerr = fmaxf(maxerr, fabsf(q[i] - want));
    }
    CHECK(maxerr < 1e-3f, "lfo quadrature = cosine (err %g)", maxerr);

    /* Slow mode: 60 per minute = 1 Hz. */
    bk_lfo_set_param(&l, BK_LFO_RATE, 60.0f);
    bk_lfo_set_param(&l, BK_LFO_SLOW, 1.0f);
    bk_lfo_reset(&l);
    bk_lfo_process(&l, a, NULL, n);
    zc = count_rising_zero(a, n);
    CHECK(zc >= 4 && zc <= 5, "lfo slow 60/min: %d cycles in 5 s", zc);
    bk_lfo_set_param(&l, BK_LFO_SLOW, 0.0f);

    /* Square pulse width. */
    bk_lfo_set_param(&l, BK_LFO_SHAPE, BK_LFO_SQUARE);
    bk_lfo_set_param(&l, BK_LFO_WIDTH, 0.25f);
    bk_lfo_set_param(&l, BK_LFO_RATE, 4.0f);
    bk_lfo_reset(&l);
    bk_lfo_process(&l, a, NULL, n);
    int high = 0;
    float maxstep = 0.0f;
    for (int i = 0; i < n; i++) {
        if (a[i] > 0.0f) high++;
        if (i) maxstep = fmaxf(maxstep, fabsf(a[i] - a[i - 1]));
    }
    CHECK(fabsf((float)high / (float)n - 0.25f) < 0.01f, "lfo pulse width 0.25: %g",
          (float)high / (float)n);
    CHECK(maxstep > 1.9f, "lfo square has hard edges");
    /* Smooth takes the edge off but keeps nearly full swing. */
    bk_lfo_set_param(&l, BK_LFO_SMOOTH, 0.2f);
    bk_lfo_reset(&l);
    bk_lfo_process(&l, a, NULL, n);
    float lo = 1.0f, hi = -1.0f;
    maxstep = 0.0f;
    for (int i = 1; i < n; i++) {
        maxstep = fmaxf(maxstep, fabsf(a[i] - a[i - 1]));
        lo = fminf(lo, a[i]); hi = fmaxf(hi, a[i]);
    }
    CHECK(maxstep < 0.05f, "lfo smooth: max step %g", maxstep);
    CHECK(hi > 0.9f && lo < -0.9f, "lfo smooth keeps the swing (%g .. %g)", lo, hi);
    bk_lfo_set_param(&l, BK_LFO_SMOOTH, 0.0f);

    /* Triangle width 1 is a rising saw; saw down falls. */
    bk_lfo_set_param(&l, BK_LFO_SHAPE, BK_LFO_SAW_DOWN);
    bk_lfo_reset(&l);
    float s0 = bk_lfo_tick(&l, NULL), s1 = bk_lfo_tick(&l, NULL);
    CHECK(s0 > 0.99f && s1 < s0, "lfo saw down starts high and falls");

    /* Sync: 1/4 note at 120 BPM = 2 Hz, locked to the beat grid. */
    bk_lfo_init(&l, SR);
    bk_lfo_set_param(&l, BK_LFO_SYNC, SYNC_1_4);
    CHECK(fabs(bk_lfo_sync_beats(SYNC_1_4) - 1.0) < 1e-12, "1/4 is one beat");
    bk_lfo_process(&l, a, NULL, n);
    zc = count_rising_zero(a, n);
    CHECK(zc >= 9 && zc <= 10, "lfo synced 1/4 @120: %d cycles in 5 s", zc);
    bk_lfo_sync(&l, 7.25);   /* a quarter into a beat: sine peak */
    float v = bk_lfo_tick(&l, NULL);
    CHECK(fabsf(v - 1.0f) < 1e-4f, "lfo sync to beat 7.25 → peak (%g)", v);

    /* Changing division bends smoothly (no jump), then relocks to grid. */
    bk_lfo_sync(&l, 0.0);
    bk_lfo_process(&l, a, NULL, (int)(0.3f * SR));
    bk_lfo_set_param(&l, BK_LFO_SYNC, SYNC_1_16);   /* 4 Hz */
    float prev = a[(int)(0.3f * SR) - 1];
    bk_lfo_process(&l, a, NULL, n);
    maxstep = fabsf(a[0] - prev);
    for (int i = 1; i < n; i++) maxstep = fmaxf(maxstep, fabsf(a[i] - a[i - 1]));
    CHECK(maxstep < 0.01f, "lfo division change is smooth (max step %g)", maxstep);
    {
        bk_lfo ref;
        bk_lfo_init(&ref, SR);
        bk_lfo_set_param(&ref, BK_LFO_SYNC, SYNC_1_16);
        bk_lfo_sync(&ref, l.beat);
        float e = 0.0f;
        for (int i = 0; i < 1000; i++) e = fmaxf(e, fabsf(bk_lfo_tick(&l, NULL) - bk_lfo_tick(&ref, NULL)));
        CHECK(e < 1e-3f, "lfo relocked to the grid after a division change (err %g)", e);
    }

    /* Tempo changes keep two synced LFOs locked together. */
    {
        bk_lfo x, y;
        bk_lfo_init(&x, SR); bk_lfo_init(&y, SR);
        bk_lfo_set_param(&x, BK_LFO_SYNC, SYNC_1_4);
        bk_lfo_set_param(&y, BK_LFO_SYNC, SYNC_1_4);
        float e = 0.0f;
        for (int i = 0; i < n; i++) {
            float t = 100.0f + 40.0f * (float)sin(i * 1e-4);
            bk_lfo_set_param(&x, BK_LFO_TEMPO, t);
            bk_lfo_set_param(&y, BK_LFO_TEMPO, t);
            e = fmaxf(e, fabsf(bk_lfo_tick(&x, NULL) - bk_lfo_tick(&y, NULL)));
        }
        CHECK(e == 0.0f, "lfo synced pair under tempo modulation (err %g)", e);
    }

    /* Retrigger restarts at `phase` on note_on. */
    bk_lfo_init(&l, SR);
    bk_lfo_set_param(&l, BK_LFO_RETRIGGER, 1.0f);
    bk_lfo_set_param(&l, BK_LFO_PHASE, 0.25f);
    bk_lfo_process(&l, a, NULL, 12345);
    bk_lfo_class.note_on(&l, 440.0f, 1.0f);
    v = bk_lfo_tick(&l, NULL);
    CHECK(fabsf(v - 1.0f) < 1e-5f, "lfo retrigger at phase 0.25 → 1 (%g)", v);
    bk_lfo_set_param(&l, BK_LFO_RETRIGGER, 0.0f);
    bk_lfo_process(&l, a, NULL, 1000);
    float before = bk_lfo_tick(&l, NULL);
    bk_lfo_class.note_on(&l, 440.0f, 1.0f);
    CHECK(fabsf(bk_lfo_tick(&l, NULL) - before) < 0.01f, "lfo free-running ignores notes");

    free(a); free(q);
}

/* ── random_lfo ───────────────────────────────────────────────────── */

static void test_random_lfo(void) {
    bk_random_lfo r;
    CHECK(bk_random_lfo_init(&r, SR) == BK_OK, "random_lfo init");
    int n = (int)(4 * SR);
    float *a = malloc(sizeof(float) * (size_t)n);

    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_RATE, 10.0f);
    bk_random_lfo_reset(&r);
    bk_random_lfo_process(&r, a, n);
    int changes = 0;
    float lo = 1.0f, hi = -1.0f;
    for (int i = 1; i < n; i++) {
        if (a[i] != a[i - 1]) changes++;
        lo = fminf(lo, a[i]); hi = fmaxf(hi, a[i]);
    }
    CHECK(changes >= 38 && changes <= 40, "random_lfo 10 Hz: %d steps in 4 s", changes);
    CHECK(lo < -0.6f && hi > 0.6f, "random_lfo spans the range (%g .. %g)", lo, hi);

    /* Small change → wander: every step at most ±2·change. */
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_CHANGE, 0.05f);
    bk_random_lfo_reset(&r);
    bk_random_lfo_process(&r, a, n);
    float maxjump = 0.0f;
    for (int i = 1; i < n; i++) maxjump = fmaxf(maxjump, fabsf(a[i] - a[i - 1]));
    CHECK(maxjump <= 0.1f + 1e-5f && maxjump > 0.0f, "random_lfo wander step %g", maxjump);
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_CHANGE, 1.0f);

    /* Glide and smooth mode: no jumps. */
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_GLIDE, 0.5f);
    bk_random_lfo_reset(&r);
    bk_random_lfo_process(&r, a, n);
    maxjump = 0.0f;
    for (int i = 1; i < n; i++) maxjump = fmaxf(maxjump, fabsf(a[i] - a[i - 1]));
    CHECK(maxjump < 0.01f, "random_lfo glide is smooth (max step %g)", maxjump);
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_GLIDE, 0.0f);
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_MODE, BK_RANDOM_LFO_SMOOTH);
    bk_random_lfo_reset(&r);
    bk_random_lfo_process(&r, a, n);
    maxjump = 0.0f;
    for (int i = 1; i < n; i++) maxjump = fmaxf(maxjump, fabsf(a[i] - a[i - 1]));
    CHECK(maxjump < 0.01f, "random_lfo smooth mode (max step %g)", maxjump);

    /* Synced: 1/16 at 120 BPM = a new value every 0.125 s, on the grid. */
    bk_random_lfo_init(&r, SR);
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_SYNC, SYNC_1_16);
    bk_random_lfo_process(&r, a, n);
    changes = 0;
    int first = -1;
    for (int i = 1; i < n; i++)
        if (a[i] != a[i - 1]) { changes++; if (first < 0) first = i; }
    CHECK(changes >= 31 && changes <= 32, "random_lfo 1/16 @120: %d steps in 4 s", changes);
    CHECK(abs(first - (int)(0.125f * SR)) <= 1, "random_lfo first step at 0.125 s (%d)", first);

    /* Retrigger draws a new value immediately. */
    bk_random_lfo_init(&r, SR);
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_RATE, 0.1f);
    bk_random_lfo_set_param(&r, BK_RANDOM_LFO_RETRIGGER, 1.0f);
    float v0 = bk_random_lfo_tick(&r);
    bk_random_lfo_class.note_on(&r, 220.0f, 1.0f);
    CHECK(bk_random_lfo_tick(&r) != v0, "random_lfo retrigger draws a new value");

    /* Different seeds, different sequences. */
    bk_random_lfo s2;
    bk_random_lfo_init(&s2, SR);
    bk_random_lfo_init(&r, SR);
    bk_random_lfo_seed(&s2, 77u);
    bk_random_lfo_reset(&s2);
    CHECK(bk_random_lfo_tick(&r) != bk_random_lfo_tick(&s2), "random_lfo seeds differ");

    free(a);
}

/* ── step_sequencer / pitch_sequencer ─────────────────────────────── */

static void test_step_sequencer(void) {
    bk_step_sequencer s;
    CHECK(bk_step_sequencer_init(&s, SR) == BK_OK, "step_sequencer init");
    const float vals[8] = { 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f };
    for (int i = 0; i < 8; i++) bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_STEP_1 + i, vals[i]);
    bk_step_sequencer_reset(&s);
    CHECK(fabsf(bk_step_sequencer_tick(&s) - 0.1f) < 1e-6f, "step_sequencer idles on step 1");

    /* Notes advance: first note plays step 1, then 2, 3 … wrapping at length. */
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_LENGTH, 3.0f);
    const int want_fwd[7] = { 0, 1, 2, 0, 1, 2, 0 };
    int ok = 1;
    for (int k = 0; k < 7; k++) {
        bk_step_sequencer_class.note_on(&s, 220.0f, 1.0f);
        if (fabsf(bk_step_sequencer_tick(&s) - vals[want_fwd[k]]) > 1e-6f) ok = 0;
    }
    CHECK(ok, "step_sequencer forward, length 3");

    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_LENGTH, 4.0f);
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_DIRECTION, BK_STEP_SEQUENCER_PING_PONG);
    bk_step_sequencer_reset(&s);
    const int want_pp[8] = { 0, 1, 2, 3, 2, 1, 0, 1 };
    ok = 1;
    for (int k = 0; k < 8; k++) {
        bk_step_sequencer_advance(&s);
        bk_step_sequencer_tick(&s);
        if (bk_step_sequencer_current_step(&s) != want_pp[k]) ok = 0;
    }
    CHECK(ok, "step_sequencer ping-pong");

    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_DIRECTION, BK_STEP_SEQUENCER_BACKWARD);
    bk_step_sequencer_reset(&s);
    bk_step_sequencer_advance(&s);
    bk_step_sequencer_tick(&s);
    int s1 = bk_step_sequencer_current_step(&s);
    bk_step_sequencer_advance(&s);
    bk_step_sequencer_tick(&s);
    CHECK(s1 == 3 && bk_step_sequencer_current_step(&s) == 2, "step_sequencer backward");

    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_DIRECTION, BK_STEP_SEQUENCER_RANDOM);
    bk_step_sequencer_reset(&s);
    int seen = 0;
    for (int k = 0; k < 200; k++) {
        bk_step_sequencer_advance(&s);
        bk_step_sequencer_tick(&s);
        int st = bk_step_sequencer_current_step(&s);
        CHECK(st >= 0 && st < 4, "step_sequencer random stays within length");
        seen |= 1 << st;
    }
    CHECK(seen == 0xF, "step_sequencer random visits every step");

    /* Clocked: 1/16 at 120 BPM → a new step every 6000 samples, on the grid. */
    bk_step_sequencer_init(&s, SR);
    for (int i = 0; i < 8; i++) bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_STEP_1 + i, vals[i]);
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_SYNC, SYNC_1_16);
    int per = (int)(0.125f * SR);
    ok = 1;
    for (int i = 0; i < 9 * per; i++) {
        float v = bk_step_sequencer_tick(&s);
        int r = i % per;
        if (r == 0 || r == per - 1) continue;   /* boundary sample: float beat clock */
        if (fabsf(v - vals[(i / per) % 8]) > 1e-6f) ok = 0;
    }
    CHECK(ok, "step_sequencer clocked 1/16 @120 steps every 0.125 s");
    bk_step_sequencer_sync(&s, 1.5);   /* 6 sixteenths in → step 7 */
    bk_step_sequencer_tick(&s);
    CHECK(bk_step_sequencer_current_step(&s) == 6, "step_sequencer sync to beat 1.5 (%d)",
          bk_step_sequencer_current_step(&s));
    /* Retrigger restarts on a note. */
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_RETRIGGER, 1.0f);
    bk_step_sequencer_class.note_on(&s, 220.0f, 1.0f);
    bk_step_sequencer_tick(&s);
    CHECK(bk_step_sequencer_current_step(&s) == 0, "step_sequencer retrigger → step 1");

    /* Linear glide of 0.1 s: halfway after 0.05 s. */
    bk_step_sequencer_init(&s, SR);
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_STEP_1, 0.0f);
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_STEP_1 + 1, 1.0f);
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_GLIDE, 0.1f);
    bk_step_sequencer_reset(&s);
    bk_step_sequencer_advance(&s);   /* step 1 */
    bk_step_sequencer_tick(&s);
    bk_step_sequencer_advance(&s);   /* step 2: glide 0 → 1 */
    float v = 0.0f;
    for (int i = 0; i <= (int)(0.05f * SR); i++) v = bk_step_sequencer_tick(&s);
    CHECK(fabsf(v - 0.5f) < 0.01f, "step_sequencer linear glide halfway (%g)", v);
    for (int i = 0; i < (int)(0.06f * SR); i++) v = bk_step_sequencer_tick(&s);
    CHECK(v == 1.0f, "step_sequencer glide arrives (%g)", v);
    /* Modulating the current step's value moves the output live. */
    bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_STEP_1 + 1, 0.25f);
    CHECK(bk_step_sequencer_tick(&s) == 0.25f, "step_sequencer follows its step live");
}

static void test_pitch_sequencer(void) {
    bk_pitch_sequencer q;
    CHECK(bk_pitch_sequencer_init(&q, SR) == BK_OK, "pitch_sequencer init");
    const bk_port_info *o = bk_unit_output(&bk_pitch_sequencer_class, 0);
    CHECK(o && strcmp(o->unit, "st") == 0 && o->min == -12.0f && o->max == 12.0f,
          "pitch_sequencer outputs semitones -12 .. 12");
    /* Steps are whole semitones. */
    bk_pitch_sequencer_set_param(&q, BK_PITCH_SEQUENCER_STEP_1, 4.4f);
    CHECK(bk_pitch_sequencer_get_param(&q, BK_PITCH_SEQUENCER_STEP_1) == 4.0f, "pitch step rounds");
    bk_pitch_sequencer_set_param(&q, BK_PITCH_SEQUENCER_STEP_1, 0.0f);

    /* Default riff 0 0 12 0 7 0 3 -5, exponential slide of 0.06 s. */
    float want[8] = { 0, 0, 12, 0, 7, 0, 3, -5 };
    int ok = 1;
    for (int k = 0; k < 8; k++) {
        bk_pitch_sequencer_advance(&q);
        float v = 0.0f;
        for (int i = 0; i < (int)(0.07f * SR); i++) v = bk_pitch_sequencer_tick(&q);
        if (v != want[k]) ok = 0;
    }
    CHECK(ok, "pitch_sequencer plays the default riff");
    /* Exponential slide is past halfway at a quarter of the time. */
    bk_pitch_sequencer_reset(&q);
    bk_pitch_sequencer_advance(&q);
    bk_pitch_sequencer_tick(&q);
    bk_pitch_sequencer_advance(&q);
    bk_pitch_sequencer_tick(&q);
    bk_pitch_sequencer_advance(&q);   /* 0 → 12 */
    float v = 0.0f;
    for (int i = 0; i <= (int)(0.015f * SR); i++) v = bk_pitch_sequencer_tick(&q);
    CHECK(v > 6.0f && v < 12.0f, "pitch_sequencer exponential slide at 1/4 time: %g st", v);
    /* Glide 0 jumps. */
    bk_pitch_sequencer_set_param(&q, BK_PITCH_SEQUENCER_GLIDE, 0.0f);
    bk_pitch_sequencer_advance(&q);   /* → 0 */
    bk_pitch_sequencer_advance(&q);   /* → 7 */
    CHECK(bk_pitch_sequencer_tick(&q) == 7.0f, "pitch_sequencer jump with glide 0");
}

/* ── noise_walk ───────────────────────────────────────────────────── */

static void test_noise_walk(void) {
    bk_noise_walk w;
    CHECK(bk_noise_walk_init(&w, SR) == BK_OK, "noise_walk init");
    int n = (int)(60 * SR);
    float *a = malloc(sizeof(float) * (size_t)n), *b = malloc(sizeof(float) * (size_t)n);

    bk_noise_walk_set_param(&w, BK_NOISE_WALK_SPEED, 0.0f);
    bk_noise_walk_process(&w, a, NULL, 1000);
    CHECK(a[0] == a[999], "noise_walk at speed 0 holds still");
    /* Moving x by hand walks the field. */
    bk_noise_walk_set_param(&w, BK_NOISE_WALK_X, 0.9f);
    float moved = bk_noise_walk_tick(&w, NULL);
    CHECK(moved != a[999], "noise_walk x moves the read point");

    bk_noise_walk_init(&w, SR);
    bk_noise_walk_set_param(&w, BK_NOISE_WALK_SPEED, 1.0f);
    bk_noise_walk_process(&w, a, b, n);
    float lo = 1.0f, hi = -1.0f, maxstep = 0.0f;
    double sab = 0, saa = 0, sbb = 0;
    for (int i = 0; i < n; i++) {
        lo = fminf(lo, a[i]); hi = fmaxf(hi, a[i]);
        if (i) maxstep = fmaxf(maxstep, fabsf(a[i] - a[i - 1]));
        sab += (double)a[i] * b[i]; saa += (double)a[i] * a[i]; sbb += (double)b[i] * b[i];
    }
    CHECK(lo < -0.6f && hi > 0.6f, "noise_walk covers the range (%g .. %g)", lo, hi);
    CHECK(maxstep < 0.001f, "noise_walk is smooth (max step %g)", maxstep);
    double corr = sab / sqrt(saa * sbb);
    CHECK(fabs(corr) < 0.3, "noise_walk second output decorrelated (r = %g)", corr);

    /* Detail adds faster motion: more zero crossings. */
    int z1 = count_rising_zero(a, n);
    bk_noise_walk_set_param(&w, BK_NOISE_WALK_DETAIL, 4.0f);
    bk_noise_walk_reset(&w);
    bk_noise_walk_process(&w, a, NULL, n);
    int z4 = count_rising_zero(a, n);
    CHECK(z4 > z1, "noise_walk detail roughens (%d vs %d crossings)", z4, z1);

    /* Seeds start in different places. */
    bk_noise_walk v2;
    bk_noise_walk_init(&w, SR);
    bk_noise_walk_init(&v2, SR);
    bk_noise_walk_seed(&v2, 5u);
    bk_noise_walk_reset(&v2);
    CHECK(bk_noise_walk_tick(&w, NULL) != bk_noise_walk_tick(&v2, NULL), "noise_walk seeds differ");
    free(a); free(b);
}

/* ── gusts ────────────────────────────────────────────────────────── */

static void test_gusts(void) {
    bk_gusts g;
    CHECK(bk_gusts_init(&g, SR) == BK_OK, "gusts init");
    float sr = 8000.0f;   /* keep the long runs cheap */
    bk_gusts_init(&g, sr);
    bk_gusts_set_param(&g, BK_GUSTS_RATE, 6.0f);
    bk_gusts_set_param(&g, BK_GUSTS_REGULARITY, 1.0f);
    bk_gusts_reset(&g);
    int n = (int)(300 * sr);   /* 5 minutes → 30 gusts */
    int onsets = 0, calm = 0, env_le_ok = 1;
    float prev_env = 0.0f, peak = 0.0f;
    for (int i = 0; i < n; i++) {
        float e, o = bk_gusts_tick(&g, &e);
        if (prev_env == 0.0f && e > 0.0f) onsets++;
        if (e == 0.0f && o == 0.0f) calm++;
        if (e < 0.0f || e > 1.0f) env_le_ok = 0;
        peak = fmaxf(peak, e);
        prev_env = e;
    }
    CHECK(onsets >= 29 && onsets <= 31, "gusts 6/min regular: %d in 5 min", onsets);
    CHECK(calm > n / 3, "gusts: calm between gusts (%d of %d)", calm, n);
    CHECK(env_le_ok && peak > 0.5f && peak <= 0.7f + 1e-6f, "gusts envelope peak %g", peak);

    /* Irregular spacing: same average, uneven gaps. */
    bk_gusts_set_param(&g, BK_GUSTS_REGULARITY, 0.0f);
    bk_gusts_set_param(&g, BK_GUSTS_WILDNESS, 0.0f);
    bk_gusts_reset(&g);
    onsets = 0; prev_env = 0.0f;
    int last = 0, gmin = n, gmax = 0;
    for (int i = 0; i < n; i++) {
        float e;
        bk_gusts_tick(&g, &e);
        if (prev_env == 0.0f && e > 0.0f) {
            if (onsets) { gmin = (i - last < gmin) ? i - last : gmin; gmax = (i - last > gmax) ? i - last : gmax; }
            onsets++; last = i;
        }
        prev_env = e;
    }
    CHECK(onsets >= 15 && onsets <= 50, "gusts irregular: %d in 5 min", onsets);
    CHECK(gmax > 3 * gmin, "gusts irregular gaps vary (%d .. %d)", gmin, gmax);

    /* A note starts a gust now, scaled by velocity. */
    bk_gusts_init(&g, sr);
    bk_gusts_set_param(&g, BK_GUSTS_RATE, 0.5f);
    g.until_next = 1e9;   /* no scheduled gust in the way */
    bk_gusts_class.note_on(&g, 0.0f, 0.5f);
    float e = 0.0f, emax = 0.0f;
    for (int i = 0; i < (int)(2 * sr); i++) { bk_gusts_tick(&g, &e); emax = fmaxf(emax, e); }
    CHECK(fabsf(emax - 0.35f) < 0.01f, "gusts note_on at velocity 0.5 → peak %g", emax);
}

/* ── lorenz ───────────────────────────────────────────────────────── */

static void test_lorenz(void) {
    bk_lorenz z;
    CHECK(bk_lorenz_init(&z, SR) == BK_OK, "lorenz init");
    float sr = 4000.0f;
    for (int c = 0; c <= 2; c++) {
        bk_lorenz_init(&z, sr);
        bk_lorenz_set_param(&z, BK_LORENZ_CHAOS, 0.5f * (float)c);
        bk_lorenz_set_param(&z, BK_LORENZ_RATE, 2.0f);
        bk_lorenz_reset(&z);
        int n = (int)(300 * sr);
        float lo[3] = { 1, 1, 1 }, hi[3] = { -1, -1, -1 }, o[3], pz = 0.0f, ppz = 0.0f;
        int clipped = 0, flips = 0, zpeaks = 0;
        float px = 0.0f;
        for (int i = 0; i < n; i++) {
            bk_lorenz_tick(&z, o);
            for (int k = 0; k < 3; k++) {
                lo[k] = fminf(lo[k], o[k]); hi[k] = fmaxf(hi[k], o[k]);
                if (fabsf(o[k]) >= 1.0f) clipped++;
            }
            if (i && (o[0] > 0.0f) != (px > 0.0f)) flips++;
            if (i > 1 && pz > ppz && pz >= o[2]) zpeaks++;
            px = o[0]; ppz = pz; pz = o[2];
        }
        for (int k = 0; k < 3; k++)
            CHECK(lo[k] < -0.6f && hi[k] > 0.6f, "lorenz chaos %g out %d spans %g .. %g",
                  0.5 * c, k, lo[k], hi[k]);
        CHECK(clipped < n / 1000, "lorenz chaos %g rarely clips (%d)", 0.5 * c, clipped);
        CHECK(flips > 20, "lorenz chaos %g hops between lobes (%d)", 0.5 * c, flips);
        float swings = (float)zpeaks / 300.0f;
        CHECK(swings > 1.4f && swings < 2.8f, "lorenz rate 2 Hz: %g swings/s", swings);
    }
    /* Seeds give different trajectories. */
    bk_lorenz a, b;
    float oa[3], ob[3];
    bk_lorenz_init(&a, SR);
    bk_lorenz_init(&b, SR);
    bk_lorenz_seed(&b, 99u);
    bk_lorenz_reset(&b);
    bk_lorenz_tick(&a, oa);
    bk_lorenz_tick(&b, ob);
    CHECK(oa[0] != ob[0], "lorenz seeds differ");
}

/* ── tides ────────────────────────────────────────────────────────── */

static void test_tides(void) {
    bk_tides t;
    CHECK(bk_tides_init(&t, SR) == BK_OK, "tides init");
    bk_tides_set_param(&t, BK_TIDES_RATE, 1.0f);
    bk_tides_set_param(&t, BK_TIDES_VARIANCE, 0.0f);
    bk_tides_reset(&t);
    int n = (int)(4 * SR);
    float *buf[4];
    for (int k = 0; k < 4; k++) buf[k] = malloc(sizeof(float) * (size_t)n);
    bk_tides_process(&t, buf, n);
    int zc = count_rising_zero(buf[0], n);
    CHECK(zc >= 3 && zc <= 4, "tides 1 Hz: %d waves in 4 s", zc);
    /* Each buoy lags the previous by a quarter cycle (0.25 s at 1 Hz). */
    int lag = (int)(0.25f * SR);
    float e = 0.0f, peak = 0.0f;
    for (int k = 1; k < 4; k++)
        for (int i = lag; i < n; i++) e = fmaxf(e, fabsf(buf[k][i] - buf[k - 1][i - lag]));
    for (int i = 0; i < n; i++) peak = fmaxf(peak, buf[0][i]);
    CHECK(e < 1e-3f, "tides buoys chase a quarter cycle apart (err %g)", e);
    CHECK(peak > 0.999f, "tides full height without variance (%g)", peak);

    /* Spread 0: all buoys move together. */
    bk_tides_set_param(&t, BK_TIDES_SPREAD, 0.0f);
    float o[4];
    bk_tides_tick(&t, o);
    CHECK(o[0] == o[1] && o[1] == o[2] && o[2] == o[3], "tides spread 0 → identical buoys");
    bk_tides_set_param(&t, BK_TIDES_SPREAD, 1.0f);

    /* Break: the steep front arrives first — each buoy rises fast and
     * ebbs slowly. */
    bk_tides_set_param(&t, BK_TIDES_BREAK, 0.8f);
    bk_tides_reset(&t);
    bk_tides_process(&t, buf, n);
    int rising = 0;
    for (int i = 1; i < n; i++) if (buf[0][i] > buf[0][i - 1]) rising++;
    CHECK((float)rising / (float)n < 0.4f, "tides break: fast rise, slow ebb (%g rising)",
          (float)rising / (float)n);
    bk_tides_set_param(&t, BK_TIDES_BREAK, 0.0f);

    /* Variance: wave heights swing between 1 − v and 1. */
    bk_tides_set_param(&t, BK_TIDES_VARIANCE, 1.0f);
    bk_tides_reset(&t);
    float lowpk = 2.0f, highpk = 0.0f, cyc = 0.0f;
    for (int i = 0; i < (int)(16 * SR); i++) {
        bk_tides_tick(&t, o);
        cyc = fmaxf(cyc, o[0]);
        if (i % (int)SR == (int)SR - 1) { lowpk = fminf(lowpk, cyc); highpk = fmaxf(highpk, cyc); cyc = 0.0f; }
    }
    CHECK(lowpk < 0.3f && highpk > 0.9f, "tides variance swell (%g .. %g)", lowpk, highpk);

    /* Sync: 1/4 at 120 BPM → 2 waves per second, locked to the beat. */
    bk_tides_init(&t, SR);
    bk_tides_set_param(&t, BK_TIDES_SYNC, SYNC_1_4);
    bk_tides_process(&t, buf, n);
    zc = count_rising_zero(buf[0], n);
    CHECK(zc >= 7 && zc <= 8, "tides synced 1/4 @120: %d waves in 4 s", zc);

    for (int k = 0; k < 4; k++) free(buf[k]);
}

void test_modsources(void) {
    const bk_unit_class *classes[] = {
        &bk_lfo_class, &bk_random_lfo_class, &bk_step_sequencer_class,
        &bk_pitch_sequencer_class, &bk_noise_walk_class, &bk_gusts_class,
        &bk_lorenz_class, &bk_tides_class,
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        CHECK(strcmp(classes[i]->category, "control") == 0, "%s: category", classes[i]->id);
        CHECK(classes[i]->outputs != NULL, "%s: declares outputs", classes[i]->id);
        bk_test_unit_class(classes[i]);
    }
    test_lfo();
    test_random_lfo();
    test_step_sequencer();
    test_pitch_sequencer();
    test_noise_walk();
    test_gusts();
    test_lorenz();
    test_tides();
}
