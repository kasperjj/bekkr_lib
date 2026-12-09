/*
 * Sampler tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f
#define N  1000

/* A ramp sample: the value at frame i is i / 1000, and cubic Hermite
 * interpolation reproduces a ramp exactly, so the output reads back the
 * playback position. */
static float g_ramp[N];
static float g_dc[N];

static bk_sample ramp_sample(void) {
    for (int i = 0; i < N; i++) g_ramp[i] = (float)i / 1000.0f;
    bk_sample s = { g_ramp, N, 1, SR, 60.0f };
    return s;
}

static bk_sample dc_sample(void) {
    for (int i = 0; i < N; i++) g_dc[i] = 1.0f;
    bk_sample s = { g_dc, N, 1, SR, 60.0f };
    return s;
}

static int near(float a, float b) { return fabsf(a - b) < 1e-4f; }

static void play(bk_sampler *s, float *buf, int n) { bk_sampler_process(s, buf, NULL, n); }

static void test_pitch(void) {
    static float buf[4096];
    bk_sampler s;
    bk_sample smp = ramp_sample();
    CHECK(bk_sampler_init(&s, SR) == BK_OK, "init");
    CHECK(bk_sampler_set_sample(&s, &smp) == BK_OK, "set sample");

    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 1200);
    int ok = 1;
    for (int i = 0; i < N; i++) ok &= near(buf[i], i / 1000.0f);
    CHECK(ok, "root key plays the sample unchanged");
    CHECK(buf[N] == 0.0f && buf[1199] == 0.0f, "silent after the end");
    CHECK(!bk_sampler_active(&s), "inactive after the end");

    bk_sampler_note_on(&s, bk_note_to_hz(72.0f), 1.0f);
    play(&s, buf, 600);
    CHECK(near(buf[100], 0.2f) && near(buf[399], 0.798f), "an octave up reads twice as fast");

    bk_sampler_set_param(&s, BK_SAMPLER_KEY_TRACK, 0.0f);
    bk_sampler_note_on(&s, bk_note_to_hz(72.0f), 1.0f);
    play(&s, buf, 200);
    CHECK(near(buf[150], 0.15f), "key track 0: every note at the recorded pitch");
    bk_sampler_set_param(&s, BK_SAMPLER_TUNE, 12.0f);
    play(&s, buf, 10);
    CHECK(near(buf[1] - buf[0], 0.002f), "tune applies while playing");
    bk_sampler_set_param(&s, BK_SAMPLER_TUNE, 0.0f);
    bk_sampler_set_param(&s, BK_SAMPLER_KEY_TRACK, 1.0f);

    /* a sample recorded at half the rate plays half as fast per output sample */
    smp.sample_rate = SR / 2.0f;
    bk_sampler_set_sample(&s, &smp);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 400);
    CHECK(near(buf[300], 0.15f) && near(buf[301], 0.1505f), "sample-rate conversion");
}

static void test_start_direction(void) {
    static float buf[2048];
    bk_sampler s;
    bk_sample smp = ramp_sample();
    bk_sampler_init(&s, SR);
    bk_sampler_set_sample(&s, &smp);
    bk_sampler_set_param(&s, BK_SAMPLER_START, 0.5f);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 10);
    CHECK(near(buf[0], 0.4995f), "start offset: %g", buf[0]);

    bk_sampler_set_param(&s, BK_SAMPLER_START, 0.0f);
    bk_sampler_set_param(&s, BK_SAMPLER_DIRECTION, BK_SAMPLER_REVERSE);
    bk_sampler_reset(&s);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 1100);
    CHECK(near(buf[0], 0.999f) && near(buf[500], 0.499f) && buf[1050] == 0.0f, "reverse");
    CHECK(!bk_sampler_active(&s), "reverse ends at the start");
}

static void test_loops(void) {
    static float buf[20000];
    bk_sampler s;
    bk_sample smp = ramp_sample();
    bk_sampler_init(&s, SR);
    bk_sampler_set_sample(&s, &smp);
    bk_sampler_set_param(&s, BK_SAMPLER_LOOP, BK_SAMPLER_LOOP_FORWARD);
    bk_sampler_set_param(&s, BK_SAMPLER_LOOP_START, 0.2f);
    bk_sampler_set_param(&s, BK_SAMPLER_LOOP_END, 0.4f);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 20000);
    float lo = 1.0f, hi = 0.0f;
    int wraps = 0;
    for (int i = 500; i < 20000; i++) {
        lo = fminf(lo, buf[i]);
        hi = fmaxf(hi, buf[i]);
        if (buf[i] < buf[i - 1]) wraps++;
    }
    CHECK(lo >= 0.1997f && hi <= 0.3997f && wraps > 90, "forward loop: %g .. %g, %d wraps", lo, hi, wraps);
    CHECK(bk_sampler_active(&s), "looping keeps the note going");

    bk_sampler_set_param(&s, BK_SAMPLER_LOOP, BK_SAMPLER_LOOP_ALTERNATE);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 20000);
    int up = 0, down = 0, jumps = 0;
    lo = 1.0f; hi = 0.0f;
    for (int i = 500; i < 20000; i++) {
        float d = buf[i] - buf[i - 1];
        if (d > 0.0f) up++;
        if (d < 0.0f) down++;
        if (fabsf(d) > 0.0011f) jumps++;
        lo = fminf(lo, buf[i]);
        hi = fmaxf(hi, buf[i]);
    }
    CHECK(up > 5000 && down > 5000 && jumps == 0 && lo >= 0.1997f && hi <= 0.3997f,
          "alternate loop bounces without jumps (%d up, %d down, %d jumps)", up, down, jumps);

    /* one shot never loops and ignores note off */
    bk_sampler_set_param(&s, BK_SAMPLER_MODE, BK_SAMPLER_ONE_SHOT);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    bk_sampler_note_off(&s, bk_note_to_hz(60.0f));
    play(&s, buf, 1100);
    CHECK(near(buf[900], 0.9f) && !bk_sampler_active(&s), "one shot plays through to the end");
}

/* A loop cut away from the waveform's period jumps at the seam; the
 * crossfade removes the jump. */
static float max_step(bk_sampler *s, float fade) {
    static float buf[48000];
    bk_sampler_set_param(s, BK_SAMPLER_LOOP_FADE, fade);
    bk_sampler_reset(s);
    bk_sampler_note_on(s, bk_note_to_hz(60.0f), 1.0f);
    bk_sampler_process(s, buf, NULL, 48000);
    float m = 0.0f;
    for (int i = 1; i < 48000; i++) m = fmaxf(m, fabsf(buf[i] - buf[i - 1]));
    return m;
}

static void test_loop_fade(void) {
    static float sine[24000];
    for (int i = 0; i < 24000; i++) sine[i] = sinf(6.2831853f * 220.0f * (float)i / SR);
    bk_sample smp = { sine, 24000, 1, SR, 60.0f };
    bk_sampler s;
    bk_sampler_init(&s, SR);
    bk_sampler_set_sample(&s, &smp);
    bk_sampler_set_param(&s, BK_SAMPLER_LOOP, BK_SAMPLER_LOOP_FORWARD);
    bk_sampler_set_param(&s, BK_SAMPLER_LOOP_START, 0.3023f);   /* a peak ...      */
    bk_sampler_set_param(&s, BK_SAMPLER_LOOP_END, 0.7159f);     /* ... and a trough */
    float natural = 6.2831853f * 220.0f / SR;
    float hard = max_step(&s, 0.0f), soft = max_step(&s, 0.2f);
    CHECK(hard > 0.3f, "unfaded seam jumps: %g", hard);
    CHECK(soft < 1.2f * natural, "faded seam is smooth: %g (natural %g)", soft, natural);

    /* reverse playback fades into the audio after the loop end */
    bk_sampler_set_param(&s, BK_SAMPLER_DIRECTION, BK_SAMPLER_REVERSE);
    soft = max_step(&s, 0.2f);
    CHECK(soft < 1.2f * natural, "faded seam in reverse: %g", soft);
}

static void test_envelope_velocity(void) {
    static float buf[4096];
    bk_sampler s;
    bk_sample smp = dc_sample();
    bk_sampler_init(&s, SR);
    bk_sampler_set_sample(&s, &smp);
    bk_sampler_set_param(&s, BK_SAMPLER_LOOP, BK_SAMPLER_LOOP_FORWARD);

    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 0.5f);
    play(&s, buf, 10);
    CHECK(near(buf[5], 0.5f), "velocity sets the level");
    bk_sampler_set_param(&s, BK_SAMPLER_VELOCITY, 0.0f);
    bk_sampler_set_param(&s, BK_SAMPLER_LEVEL, 0.8f);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 0.5f);
    play(&s, buf, 1000);
    CHECK(near(buf[999], 0.8f), "velocity 0 ignores it; level scales");
    bk_sampler_set_param(&s, BK_SAMPLER_LEVEL, 1.0f);

    bk_sampler_set_param(&s, BK_SAMPLER_RELEASE, 0.01f);
    bk_sampler_note_off(&s, bk_note_to_hz(61.0f));
    play(&s, buf, 10);
    CHECK(near(buf[9], 1.0f), "note off for another note is ignored");
    bk_sampler_note_off(&s, bk_note_to_hz(60.0f));
    play(&s, buf, 600);
    CHECK(near(buf[239], 0.5f) && buf[599] == 0.0f && !bk_sampler_active(&s),
          "linear release: %g", buf[239]);

    bk_sampler_set_param(&s, BK_SAMPLER_ATTACK, 0.01f);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 1000);
    CHECK(near(buf[239], 0.5f) && near(buf[999], 1.0f), "linear attack: %g", buf[239]);
}

static void test_retrigger(void) {
    static float sine[48000], buf[4096];
    for (int i = 0; i < 48000; i++) sine[i] = sinf(6.2831853f * 220.0f * (float)i / SR);
    bk_sample smp = { sine, 48000, 1, SR, 60.0f };
    bk_sampler s;
    bk_sampler_init(&s, SR);
    bk_sampler_set_sample(&s, &smp);
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf, 55);                          /* a quarter cycle: at the peak */
    bk_sampler_note_on(&s, bk_note_to_hz(60.0f), 1.0f);
    play(&s, buf + 55, 1000);
    float m = 0.0f;
    for (int i = 1; i < 1055; i++) m = fmaxf(m, fabsf(buf[i] - buf[i - 1]));
    CHECK(m < 0.06f, "retrigger at the peak does not click: step %g", m);
    CHECK(fabsf(buf[54]) > 0.99f, "retriggered at the peak");
}

static void test_classes(void) {
    static float st[2 * N], l[512], r[512];
    for (int i = 0; i < N; i++) { st[2 * i] = (float)i / 1000.0f; st[2 * i + 1] = -(float)i / 1000.0f; }
    bk_sample smp = { st, N, 2, SR, 60.0f };
    const bk_unit_class *cls = bk_sampler_build(&smp, "test_stereo", "Test Stereo");
    CHECK(cls && cls->num_outputs == 2, "stereo sample: two outputs");
    if (!cls) return;
    CHECK(bk_sampler_class_sample(cls) && bk_sampler_class_sample(cls)->channels == 2, "class sample");
    void *u = bk_unit_new(cls, SR);
    cls->note_on(u, bk_note_to_hz(60.0f), 1.0f);
    cls->process(u, NULL, (float *[]){ l, r }, 512);
    CHECK(near(l[300], 0.3f) && near(r[300], -0.3f), "stereo playback");
    bk_sampler *typed = (bk_sampler *)u;
    bk_sampler_note_on(typed, bk_note_to_hz(60.0f), 1.0f);
    bk_sampler_process(typed, l, NULL, 512);
    CHECK(near(l[300], 0.0f), "stereo mixed to mono without a right buffer");
    bk_unit_free(u);
    bk_test_unit_class(cls);

    /* as a poly voice */
    const bk_unit_class *poly = bk_poly_build(cls, 4, "test_sampler_poly", "Sampler Poly");
    CHECK(poly != NULL, "sampler poly");
    if (poly) {
        u = bk_unit_new(poly, SR);
        poly->note_on(u, bk_note_to_hz(60.0f), 1.0f);
        poly->note_on(u, bk_note_to_hz(67.0f), 1.0f);
        poly->process(u, NULL, (float *[]){ l, r }, 256);
        CHECK(fabsf(l[200]) > 0.1f && bk_poly_voices_sounding(u) == 2, "two sampled voices");
        bk_unit_free(u);
        bk_poly_class_free(poly);
    }
    bk_sampler_class_free(cls);

    static float mono[N];
    for (int i = 0; i < N; i++) mono[i] = sinf(0.05f * (float)i);
    bk_sample m = { mono, N, 1, SR, 69.0f };
    cls = bk_sampler_build(&m, "test_mono", "Test Mono");
    CHECK(cls && cls->num_outputs == 1, "mono sample: one output");
    if (cls) {
        bk_test_unit_class(cls);
        bk_sampler_class_free(cls);
    }

    bk_sample bad = smp;
    bad.channels = 3;
    CHECK(bk_sampler_build(&bad, "x", "X") == NULL, "three channels rejected");
    bad = smp; bad.data = NULL;
    CHECK(bk_sampler_build(&bad, "x", "X") == NULL, "no data rejected");
    bad = smp; bad.sample_rate = 0.0f;
    bk_sampler s;
    bk_sampler_init(&s, SR);
    CHECK(bk_sampler_set_sample(&s, &bad) == BK_ERR_ARGUMENT, "invalid sample rejected");
    bk_sampler_class_free(&bk_sampler_class);   /* ignored */

    /* the registered class is silent until it has a sample */
    u = bk_unit_new(&bk_sampler_class, SR);
    bk_sampler_class.note_on(u, 440.0f, 1.0f);
    bk_sampler_class.process(u, NULL, (float *[]){ l }, 512);
    CHECK(l[100] == 0.0f && !bk_sampler_class.active(u), "no sample: silent");
    bk_sampler_set_sample((bk_sampler *)u, &smp);
    bk_sampler_class.note_on(u, bk_note_to_hz(60.0f), 1.0f);
    bk_sampler_class.process(u, NULL, (float *[]){ l }, 512);
    CHECK(near(l[300], 0.0f) && bk_sampler_class.active(u), "registered class: stereo mixed to mono");
    bk_unit_free(u);
}

void test_sampler(void) {
    test_pitch();
    test_start_direction();
    test_loops();
    test_loop_fade();
    test_envelope_velocity();
    test_retrigger();
    test_classes();
}
