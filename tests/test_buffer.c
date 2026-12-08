/*
 * Tests for the buffer-based units: granular, granular_blur,
 * granular_freeze, granular_scrub, reverse, stutter, tape_loop,
 * tape_echo, tape.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/granular.h"
#include "bekkr/granular_blur.h"
#include "bekkr/granular_freeze.h"
#include "bekkr/granular_scrub.h"
#include "bekkr/reverse.h"
#include "bekkr/stutter.h"
#include "bekkr/tape_loop.h"
#include "bekkr/tape_echo.h"
#include "bekkr/tape.h"

#define SR 44100.0f
#define TWO_PI_F 6.28318530718f

static int rising_zero_crossings(const float *x, int n) {
    int count = 0;
    for (int i = 1; i < n; i++)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) count++;
    return count;
}

static double rms(const float *x, int n) {
    double acc = 0.0;
    for (int i = 0; i < n; i++) acc += (double)x[i] * x[i];
    return sqrt(acc / n);
}

/* ── granular ─────────────────────────────────────────────────────── */

static void test_granular(void) {
    const int n = 44100;
    float *in = calloc(n, sizeof(float)), *out = calloc(n, sizeof(float));
    size_t size = bk_granular_memory_size(SR);
    void *mem = malloc(size);
    bk_granular g;
    CHECK(bk_granular_init(&g, SR, mem, size) == BK_OK, "granular init");

    /* Echo time: a burst comes back `time` later and not before. */
    bk_granular_set_param(&g, BK_GRANULAR_TIME, 0.2f);
    bk_granular_set_param(&g, BK_GRANULAR_JITTER, 0.0f);
    bk_granular_set_param(&g, BK_GRANULAR_FEEDBACK, 0.0f);
    bk_granular_set_param(&g, BK_GRANULAR_TEXTURE, 1.0f);
    bk_granular_set_param(&g, BK_GRANULAR_MIX, 1.0f);
    for (int i = 0; i < 2205; i++) in[i] = 0.5f * bk_test_noise();
    bk_granular_process(&g, in, out, n);
    double early = rms(out, 8000), late = rms(out + 8820, 2205);
    CHECK(early == 0.0, "granular: output before the tap time %g", early);
    CHECK(late > 0.05, "granular: echo at the tap time %g", late);

    /* Pitch +12 doubles the frequency of a sine. */
    for (int i = 0; i < n; i++) in[i] = 0.5f * sinf(TWO_PI_F * 220.0f * (float)i / SR);
    bk_granular_set_param(&g, BK_GRANULAR_PITCH, 12.0f);
    bk_granular_set_param(&g, BK_GRANULAR_TIME, 0.2f);
    bk_granular_reset(&g);
    bk_granular_process(&g, in, out, n);
    int zc = rising_zero_crossings(out + 22050, 22050);
    CHECK(zc > 190 && zc < 230, "granular pitch +12: %d cycles in 0.5 s, want ~220", zc);

    /* Seeding: same seed → identical, different seed → different. */
    for (int i = 0; i < n; i++) in[i] = 0.5f * bk_test_noise();
    bk_granular_set_param(&g, BK_GRANULAR_JITTER, 1.0f);
    bk_granular_set_param(&g, BK_GRANULAR_PITCH, 0.0f);
    float *out2 = calloc(n, sizeof(float));
    bk_granular_seed(&g, 7);
    bk_granular_reset(&g);
    bk_granular_process(&g, in, out, n);
    bk_granular_reset(&g);
    bk_granular_process(&g, in, out2, n);
    CHECK(memcmp(out, out2, n * sizeof(float)) == 0, "granular: reset replays the seed");
    bk_granular_seed(&g, 8);
    bk_granular_reset(&g);
    bk_granular_process(&g, in, out2, n);
    CHECK(memcmp(out, out2, n * sizeof(float)) != 0, "granular: seed changes the cloud");
    free(out2);
    free(mem); free(in); free(out);
}

/* ── granular_blur ────────────────────────────────────────────────── */

static void test_granular_blur(void) {
    const int n = 44100;
    float *in = calloc(n, sizeof(float)), *out = calloc(n, sizeof(float));
    size_t size = bk_granular_blur_memory_size(SR);
    void *mem = malloc(size);
    bk_granular_blur b;
    CHECK(bk_granular_blur_init(&b, SR, mem, size) == BK_OK, "blur init");
    bk_granular_blur_set_param(&b, BK_GRANULAR_BLUR_AMOUNT, 0.0f);   /* 30 ms grains */
    bk_granular_blur_set_param(&b, BK_GRANULAR_BLUR_FEEDBACK, 0.0f);
    bk_granular_blur_set_param(&b, BK_GRANULAR_BLUR_MIX, 1.0f);

    /* Grains read at least one grain length behind the input. */
    in[0] = 1.0f;
    bk_granular_blur_process(&b, in, out, n);
    double early = rms(out, 1300);
    CHECK(early == 0.0, "blur: nothing before one grain length (%g)", early);
    float peak = 0.0f;
    for (int i = 0; i < n; i++) peak = fmaxf(peak, fabsf(out[i]));
    CHECK(peak > 0.01f, "blur: impulse smeared into the output (%g)", peak);

    /* A steady sine keeps roughly its level through the blur. */
    for (int i = 0; i < n; i++) in[i] = 0.5f * sinf(TWO_PI_F * 330.0f * (float)i / SR);
    bk_granular_blur_set_param(&b, BK_GRANULAR_BLUR_AMOUNT, 0.5f);
    bk_granular_blur_reset(&b);
    bk_granular_blur_process(&b, in, out, n);
    double ratio = rms(out + 22050, 22050) / rms(in + 22050, 22050);
    CHECK(ratio > 0.3 && ratio < 1.5, "blur: level ratio %g", ratio);
    free(mem); free(in); free(out);
}

/* ── granular_freeze ──────────────────────────────────────────────── */

static void test_granular_freeze(void) {
    const int n = 22050;
    float *in = calloc(n, sizeof(float)), *out = calloc(n, sizeof(float));
    float *zero = calloc(n, sizeof(float));
    size_t size = bk_granular_freeze_memory_size(SR);
    void *mem = malloc(size);
    bk_granular_freeze f;
    CHECK(bk_granular_freeze_init(&f, SR, mem, size) == BK_OK, "freeze init");
    bk_granular_freeze_set_param(&f, BK_GRANULAR_FREEZE_MIX, 1.0f);

    /* Not frozen: the input passes through untouched. */
    for (int i = 0; i < n; i++) in[i] = 0.5f * sinf(TWO_PI_F * 440.0f * (float)i / SR);
    bk_granular_freeze_process(&f, in, out, n);
    CHECK(memcmp(in, out, n * sizeof(float)) == 0, "freeze: bypass when not frozen");
    bk_granular_freeze_process(&f, in, out, n);

    /* Frozen: the captured sine keeps sounding over silent input. */
    bk_granular_freeze_note_on(&f);
    bk_granular_freeze_note_on(&f);
    CHECK(bk_granular_freeze_is_frozen(&f), "freeze: frozen after note on");
    bk_granular_freeze_process(&f, zero, out, n);
    bk_granular_freeze_process(&f, zero, out, n);
    double held = rms(out, n);
    CHECK(held > 0.1, "freeze: sustain over silence %g", held);
    int zc = rising_zero_crossings(out, n);
    CHECK(zc > 200 && zc < 240, "freeze: holds the pitch, %d cycles in 0.5 s", zc);

    /* Two notes held: one release keeps the freeze. */
    bk_granular_freeze_note_off(&f);
    CHECK(bk_granular_freeze_is_frozen(&f), "freeze: still held by the second note");
    bk_granular_freeze_note_off(&f);
    CHECK(!bk_granular_freeze_is_frozen(&f), "freeze: released by the last note off");
    bk_granular_freeze_process(&f, zero, out, n);  /* grain tails finish */
    bk_granular_freeze_process(&f, in, out, n);
    CHECK(memcmp(in, out, n * sizeof(float)) == 0, "freeze: bypass after release");

    /* active: while frozen, and after release until the last grain ends. */
    CHECK(!bk_granular_freeze_active(&f), "freeze: idle when not frozen");
    bk_granular_freeze_note_on(&f);
    CHECK(bk_granular_freeze_active(&f), "freeze: active when frozen");
    bk_granular_freeze_process(&f, zero, out, n);
    bk_granular_freeze_note_off(&f);
    CHECK(bk_granular_freeze_active(&f), "freeze: active while grains finish");
    int idle_at = -1;
    for (int i = 0; i < n && idle_at < 0; i++) {
        bk_granular_freeze_tick(&f, 0.0f);
        if (!bk_granular_freeze_active(&f)) idle_at = i;
    }
    CHECK(idle_at > 0, "freeze: idle once the grains end (%d)", idle_at);
    free(mem); free(in); free(out); free(zero);
}

/* ── granular_scrub ───────────────────────────────────────────────── */

static void test_granular_scrub(void) {
    const int n = 88200;
    float *in = calloc(n, sizeof(float)), *out = calloc(n, sizeof(float));
    float *zero = calloc(n, sizeof(float));
    size_t size = bk_granular_scrub_memory_size(SR);
    void *mem = malloc(size);
    bk_granular_scrub s;
    CHECK(bk_granular_scrub_init(&s, SR, mem, size) == BK_OK, "scrub init");

    /* First second silent, second second a sine: scrubbing the newest
     * half sounds, the oldest half doesn't. */
    for (int i = n / 2; i < n; i++) in[i] = 0.5f * sinf(TWO_PI_F * 440.0f * (float)i / SR);
    bk_granular_scrub_process(&s, in, out, n);
    bk_granular_scrub_set_param(&s, BK_GRANULAR_SCRUB_FREEZE, 1.0f);
    bk_granular_scrub_set_param(&s, BK_GRANULAR_SCRUB_POSITION, 0.75f);
    bk_granular_scrub_process(&s, zero, out, n / 2);
    double newest = rms(out + 4410, n / 2 - 4410);
    bk_granular_scrub_set_param(&s, BK_GRANULAR_SCRUB_POSITION, 0.2f);
    bk_granular_scrub_process(&s, zero, out, n / 2);
    double oldest = rms(out + 22050, n / 2 - 22050);
    CHECK(newest > 0.1, "scrub: frozen sine at position 0.75 (%g)", newest);
    CHECK(oldest < 1e-6, "scrub: silent first second at position 0.2 (%g)", oldest);

    /* Reset keeps the recording while frozen, clears it otherwise. */
    bk_granular_scrub_set_param(&s, BK_GRANULAR_SCRUB_POSITION, 0.75f);
    bk_granular_scrub_reset(&s);
    bk_granular_scrub_process(&s, zero, out, n / 2);
    CHECK(rms(out + 4410, n / 2 - 4410) > 0.1, "scrub: frozen recording survives reset");
    bk_granular_scrub_set_param(&s, BK_GRANULAR_SCRUB_FREEZE, 0.0f);
    bk_granular_scrub_reset(&s);
    bk_granular_scrub_process(&s, zero, out, n / 2);
    CHECK(rms(out, n / 2) == 0.0, "scrub: reset clears when not frozen");
    free(mem); free(in); free(out); free(zero);
}

/* ── reverse ──────────────────────────────────────────────────────── */

static void test_reverse(void) {
    const int n = 66150;
    float *in = calloc(n, sizeof(float)), *out = calloc(n, sizeof(float));
    size_t size = bk_reverse_memory_size(SR);
    void *mem = malloc(size);
    bk_reverse r;
    CHECK(bk_reverse_init(&r, SR, mem, size) == BK_OK, "reverse init");
    bk_reverse_set_param(&r, BK_REVERSE_TIME, 0.5f);  /* 22050-sample chunks */
    bk_reverse_set_param(&r, BK_REVERSE_TONE, 0.0f);
    bk_reverse_set_param(&r, BK_REVERSE_MIX, 1.0f);

    /* An impulse at sample 1000 is played back from the second chunk,
     * which starts at 22050 reading backwards from sample 22050. */
    in[1000] = 1.0f;
    bk_reverse_process(&r, in, out, n);
    int at = -1;
    float peak = 0.0f;
    for (int i = 0; i < n; i++)
        if (fabsf(out[i]) > peak) { peak = fabsf(out[i]); at = i; }
    CHECK(at == 22050 + (22050 - 1000), "reverse: impulse at %d, want %d", at, 43100);
    CHECK(fabsf(peak - 1.0f) < 1e-6f, "reverse: unity gain %g", peak);

    /* A rising ramp comes back falling. */
    for (int i = 0; i < n; i++) in[i] = 0.5f * (float)(i % 22050) / 22050.0f;
    bk_reverse_reset(&r);
    bk_reverse_process(&r, in, out, n);
    CHECK(out[22050 + 5000] > out[22050 + 15000], "reverse: ramp reversed");
    free(mem); free(in); free(out);
}

/* ── stutter ──────────────────────────────────────────────────────── */

static void test_stutter(void) {
    const int n = 88200;
    float *in = calloc(n, sizeof(float)), *out = calloc(n, sizeof(float));
    float *zero = calloc(n, sizeof(float));
    size_t size = bk_stutter_memory_size(SR);
    void *mem = malloc(size);
    bk_stutter s;
    CHECK(bk_stutter_init(&s, SR, mem, size) == BK_OK, "stutter init");

    /* Record exactly one buffer of a 0..1 ramp, so the value is the
     * chronological position; freeze and loop slice 2 of 4. */
    for (int i = 0; i < n; i++) in[i] = (float)i / (float)n;
    bk_stutter_process(&s, in, out, n);
    bk_stutter_set_param(&s, BK_STUTTER_FREEZE, 1.0f);
    bk_stutter_set_param(&s, BK_STUTTER_SLICES, 4.0f);
    bk_stutter_set_param(&s, BK_STUTTER_POSITION, 2.0f);
    bk_stutter_process(&s, zero, out, 2000);  /* slice-change crossfade */
    bk_stutter_process(&s, zero, out, n);
    float lo = 1.0f, hi = 0.0f;
    for (int i = 0; i < n; i++) { lo = fminf(lo, out[i]); hi = fmaxf(hi, out[i]); }
    CHECK(lo >= 0.5f - 1e-4f && hi <= 0.75f + 1e-4f, "stutter: slice 2 range %g..%g", lo, hi);
    CHECK(hi - lo > 0.2f, "stutter: playhead moves through the slice");

    /* Speed 0 while frozen holds one value. */
    bk_stutter_set_param(&s, BK_STUTTER_SPEED, 0.0f);
    bk_stutter_process(&s, zero, out, 1000);
    CHECK(out[999] == out[500], "stutter: speed 0 holds");

    /* Position past the slice count plays the last slice. */
    bk_stutter_set_param(&s, BK_STUTTER_SPEED, 1.0f);
    bk_stutter_set_param(&s, BK_STUTTER_POSITION, 12.0f);
    bk_stutter_process(&s, zero, out, 2000);
    bk_stutter_process(&s, zero, out, 4000);
    CHECK(out[3999] > 0.75f, "stutter: position clamps to the last slice (%g)", out[3999]);
    free(mem); free(in); free(out); free(zero);
}

/* ── tape_loop ────────────────────────────────────────────────────── */

static void test_tape_loop(void) {
    const int n = 88200;
    float *in = calloc(n, sizeof(float)), *out = calloc(n, sizeof(float));
    float *zero = calloc(n, sizeof(float));
    size_t size = bk_tape_loop_memory_size(SR);
    void *mem = malloc(size);
    bk_tape_loop t;
    CHECK(bk_tape_loop_init(&t, SR, mem, size) == BK_OK, "tape loop init");

    for (int i = 0; i < n; i++) in[i] = (float)i / (float)n;
    bk_tape_loop_process(&t, in, out, n);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_FREEZE, 1.0f);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_TRIM_IN, 0.25f);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_TRIM_OUT, 0.5f);
    bk_tape_loop_process(&t, zero, out, n);
    float lo = 1.0f, hi = 0.0f;
    for (int i = 0; i < n; i++) { lo = fminf(lo, out[i]); hi = fmaxf(hi, out[i]); }
    CHECK(lo >= 0.25f - 1e-4f && hi <= 0.5f + 1e-4f, "tape loop: trim range %g..%g", lo, hi);

    /* Reverse: the ramp plays falling. */
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_SPEED, -1.0f);
    bk_tape_loop_process(&t, zero, out, 1000);
    int falling = 0;
    for (int i = 1; i < 1000; i++) falling += out[i] < out[i - 1];
    CHECK(falling > 990, "tape loop: reverse playback (%d/999 falling)", falling);

    /* Drive squashes a loud loop asymmetrically (even harmonics). */
    for (int i = 0; i < n; i++) in[i] = 0.9f * sinf(TWO_PI_F * 100.0f * (float)i / SR);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_FREEZE, 0.0f);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_SPEED, 1.0f);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_TRIM_IN, 0.0f);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_TRIM_OUT, 1.0f);
    bk_tape_loop_set_param(&t, BK_TAPE_LOOP_DRIVE, 1.0f);
    bk_tape_loop_reset(&t);
    bk_tape_loop_process(&t, in, out, n);
    float pos = 0.0f, neg = 0.0f;
    for (int i = n / 2; i < n; i++) { pos = fmaxf(pos, out[i]); neg = fmaxf(neg, -out[i]); }
    CHECK(pos < 0.95f && neg > pos + 0.1f, "tape loop: drive shape +%g / -%g", pos, neg);
    free(mem); free(in); free(out); free(zero);
}

/* ── tape_echo ────────────────────────────────────────────────────── */

static void test_tape_echo(void) {
    size_t size = bk_tape_echo_memory_size(SR, 1.0f);
    void *mem = calloc(1, size);
    bk_tape_echo e;
    CHECK(bk_tape_echo_init(&e, SR, mem, size) == BK_OK, "tape echo init");
    CHECK(bk_tape_echo_max_time(&e) >= 1.0f, "tape echo max time %g", bk_tape_echo_max_time(&e));
    bk_tape_echo_set_param(&e, BK_TAPE_ECHO_TIME, 0.1f);
    bk_tape_echo_set_param(&e, BK_TAPE_ECHO_FEEDBACK, 0.0f);
    bk_tape_echo_set_param(&e, BK_TAPE_ECHO_AGE, 0.0f);
    bk_tape_echo_set_param(&e, BK_TAPE_ECHO_MIX, 1.0f);
    int at = -1;
    float peak = 0.0f;
    for (int i = 0; i < 8820; i++) {
        float y = bk_tape_echo_tick(&e, i == 0 ? 1.0f : 0.0f);
        if (fabsf(y) > peak) { peak = fabsf(y); at = i; }
    }
    CHECK(abs(at - 4410) <= 2, "tape echo at %d, want 4410", at);

    /* Age wobbles the delay: a steady sine comes back with a moving
     * pitch, so its zero-crossing spacing varies more. */
    double spread[2];
    for (int k = 0; k < 2; k++) {
        bk_tape_echo_set_param(&e, BK_TAPE_ECHO_AGE, k ? 1.0f : 0.0f);
        bk_tape_echo_reset(&e);
        int last = -1, mn = 1 << 30, mx = 0;
        float prev = 0.0f;
        for (int i = 0; i < 88200; i++) {
            float y = bk_tape_echo_tick(&e, 0.5f * sinf(TWO_PI_F * 1000.0f * (float)i / SR));
            if (i > 8820 && prev < 0.0f && y >= 0.0f) {
                if (last >= 0) { mn = mn < i - last ? mn : i - last; mx = mx > i - last ? mx : i - last; }
                last = i;
            }
            prev = y;
        }
        spread[k] = mx - mn;
    }
    CHECK(spread[0] <= 1 && spread[1] >= 2, "tape echo age wobble: %g vs %g", spread[0], spread[1]);
    free(mem);
}

/* ── tape ─────────────────────────────────────────────────────────── */

/* RMS gain of the tape for a stereo sine at `hz`. */
static double tape_gain(bk_tape *t, float hz) {
    bk_tape_reset(t);
    double acc_in = 0.0, acc_out = 0.0;
    for (int i = 0; i < 44100; i++) {
        float x = 0.25f * sinf(TWO_PI_F * hz * (float)i / SR);
        float l = x, r = x;
        bk_tape_tick(t, &l, &r);
        if (i >= 22050) { acc_in += x * x; acc_out += 0.5 * (l * l + r * r); }
    }
    return sqrt(acc_out / acc_in);
}

static void test_tape(void) {
    size_t size = bk_tape_memory_size(SR);
    void *mem = malloc(size);
    bk_tape t;
    CHECK(bk_tape_init(&t, SR, mem, size) == BK_OK, "tape init");
    bk_tape_set_param(&t, BK_TAPE_DRIVE, 0.0f);
    bk_tape_set_param(&t, BK_TAPE_WOW, 0.0f);
    bk_tape_set_param(&t, BK_TAPE_TONE, 20000.0f);
    double pass = tape_gain(&t, 200.0f);
    CHECK(pass > 0.97 && pass < 1.03, "tape: clean passband gain %g", pass);
    bk_tape_set_param(&t, BK_TAPE_TONE, 2000.0f);
    double dark = tape_gain(&t, 10000.0f);
    CHECK(dark < 0.3, "tape: dark tone at 10 kHz %g", dark);

    /* Clean settings: output is the input delayed by 4 ms + 1 sample. */
    bk_tape_set_param(&t, BK_TAPE_TONE, 20000.0f);
    bk_tape_reset(&t);
    int at = -1;
    float peak = 0.0f;
    for (int i = 0; i < 1000; i++) {
        float l = i == 0 ? 1.0f : 0.0f, r = l;
        bk_tape_tick(&t, &l, &r);
        if (fabsf(l) > peak) { peak = fabsf(l); at = i; }
    }
    CHECK(abs(at - 177) <= 1, "tape: latency %d, want ~177", at);

    /* Drive saturates: a loud sine comes out with squashed peaks. */
    bk_tape_set_param(&t, BK_TAPE_DRIVE, 1.0f);
    bk_tape_reset(&t);
    float pk = 0.0f;
    for (int i = 0; i < 44100; i++) {
        float x = 0.9f * sinf(TWO_PI_F * 100.0f * (float)i / SR), l = x, r = x;
        bk_tape_tick(&t, &l, &r);
        if (i > 22050) pk = fmaxf(pk, fabsf(l));
    }
    CHECK(pk < 0.85f, "tape: drive compresses peaks (%g)", pk);

    /* Seeding the scrape: same seed same wobble, another seed another. */
    bk_tape_set_param(&t, BK_TAPE_DRIVE, 0.0f);
    bk_tape_set_param(&t, BK_TAPE_WOW, 1.0f);
    static float runs[3][4800];
    const uint32_t seeds[3] = { 11u, 11u, 12u };
    for (int k = 0; k < 3; k++) {
        bk_tape_seed(&t, seeds[k]);
        bk_tape_reset(&t);
        for (int i = 0; i < 4800; i++) {
            float l = sinf(TWO_PI_F * 1000.0f * (float)i / SR), r = l;
            bk_tape_tick(&t, &l, &r);
            runs[k][i] = l;
        }
    }
    CHECK(memcmp(runs[0], runs[1], sizeof(runs[0])) == 0, "tape: seed repeatable");
    CHECK(memcmp(runs[0], runs[2], sizeof(runs[0])) != 0, "tape: seed changes the scrape");
    free(mem);
}

void test_buffer(void) {
    bk_test_unit_class(&bk_granular_class);
    bk_test_unit_class(&bk_granular_blur_class);
    bk_test_unit_class(&bk_granular_freeze_class);
    bk_test_unit_class(&bk_granular_scrub_class);
    bk_test_unit_class(&bk_reverse_class);
    bk_test_unit_class(&bk_stutter_class);
    bk_test_unit_class(&bk_tape_loop_class);
    bk_test_unit_class(&bk_tape_echo_class);
    bk_test_unit_class(&bk_tape_class);
    test_granular();
    test_granular_blur();
    test_granular_freeze();
    test_granular_scrub();
    test_reverse();
    test_stutter();
    test_tape_loop();
    test_tape_echo();
    test_tape();
}
