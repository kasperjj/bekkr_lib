/*
 * Envelopes and control processors: env_ad, env_ahd, env_adsr,
 * env_follower, slew, sample_hold, combine, mod_invert, mod_delay.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/env_ad.h"
#include "bekkr/env_ahd.h"
#include "bekkr/env_adsr.h"
#include "bekkr/env_follower.h"
#include "bekkr/slew.h"
#include "bekkr/sample_hold.h"
#include "bekkr/combine.h"
#include "bekkr/mod_invert.h"
#include "bekkr/mod_delay.h"

#define SR 48000.0f

static int near(double a, double b, double tol) { return fabs(a - b) <= tol; }

/* Run an AD envelope for n samples, return the last value. */
static float run_ad(bk_env_ad *e, int n) {
    float v = 0.0f;
    for (int i = 0; i < n; i++) v = bk_env_ad_tick(e);
    return v;
}
static float run_ahd(bk_env_ahd *e, int n) {
    float v = 0.0f;
    for (int i = 0; i < n; i++) v = bk_env_ahd_tick(e);
    return v;
}
static float run_adsr(bk_env_adsr *e, int n) {
    float v = 0.0f;
    for (int i = 0; i < n; i++) v = bk_env_adsr_tick(e);
    return v;
}

static void test_env_ad(void) {
    bk_env_ad e;
    CHECK(bk_env_ad_init(&e, SR) == BK_OK, "env_ad init");
    bk_env_ad_set_param(&e, BK_ENV_AD_ATTACK, 0.01f);   /* 480 samples */
    bk_env_ad_set_param(&e, BK_ENV_AD_DECAY, 0.1f);     /* 4800 samples */
    CHECK(!bk_env_ad_active(&e) && bk_env_ad_tick(&e) == 0.0f, "env_ad idle at rest");

    bk_env_ad_note_on(&e, 440.0f, 1.0f);
    float mid = run_ad(&e, 240);
    CHECK(near(mid, 0.5, 0.01), "env_ad linear attack midpoint %g", mid);
    float pk = run_ad(&e, 240);
    CHECK(near(pk, 1.0, 0.01), "env_ad reaches peak at attack time %g", pk);
    bk_env_ad_note_off(&e, 440.0f);   /* AD ignores the gate length */
    float half = run_ad(&e, 2400);
    CHECK(near(half, 0.5, 0.01), "env_ad linear decay midpoint %g", half);
    run_ad(&e, 2410);
    CHECK(!bk_env_ad_active(&e), "env_ad idle after attack + decay");

    /* Curves: negative is snappy (fast first), positive slow first. */
    bk_env_ad_set_param(&e, BK_ENV_AD_ATTACK_CURVE, -1.0f);
    bk_env_ad_note_on(&e, 440.0f, 1.0f);
    float snappy = run_ad(&e, 120);
    bk_env_ad_reset(&e);
    bk_env_ad_set_param(&e, BK_ENV_AD_ATTACK_CURVE, 1.0f);
    bk_env_ad_note_on(&e, 440.0f, 1.0f);
    float soft = run_ad(&e, 120);
    CHECK(snappy > 0.75f && soft < 0.01f, "env_ad curves: snappy %g soft %g", snappy, soft);
    bk_env_ad_set_param(&e, BK_ENV_AD_ATTACK_CURVE, 0.0f);

    /* Velocity amount scales the peak. */
    bk_env_ad_reset(&e);
    bk_env_ad_set_param(&e, BK_ENV_AD_VELOCITY, 1.0f);
    bk_env_ad_note_on(&e, 440.0f, 0.5f);
    pk = run_ad(&e, 480);
    CHECK(near(pk, 0.5, 0.01), "env_ad velocity peak %g", pk);
    bk_env_ad_set_param(&e, BK_ENV_AD_VELOCITY, 0.0f);

    /* Retrigger continues from the current level; reset jumps to 0. */
    bk_env_ad_reset(&e);
    bk_env_ad_note_on(&e, 440.0f, 1.0f);
    float before = run_ad(&e, 480 + 1200);   /* mid-decay, ~0.75 */
    bk_env_ad_note_on(&e, 440.0f, 1.0f);
    float after = bk_env_ad_tick(&e);
    CHECK(after >= before && after - before < 0.01f, "env_ad smooth retrigger %g -> %g",
          before, after);
    float rest = run_ad(&e, 119);   /* remaining attack is ~25% of 480 */
    CHECK(near(rest, 1.0, 0.02), "env_ad retrigger takes the remaining attack %g", rest);
    bk_env_ad_set_param(&e, BK_ENV_AD_TRIGGER, BK_ENV_RESET);
    run_ad(&e, 1200);
    bk_env_ad_note_on(&e, 440.0f, 1.0f);
    after = bk_env_ad_tick(&e);
    CHECK(after < 0.01f, "env_ad reset trigger restarts from zero %g", after);

    /* Legato: an overlapping note doesn't restart. */
    bk_env_ad_reset(&e);
    bk_env_ad_set_param(&e, BK_ENV_AD_TRIGGER, BK_ENV_LEGATO);
    bk_env_ad_note_on(&e, 440.0f, 1.0f);
    before = run_ad(&e, 480 + 1200);
    bk_env_ad_note_on(&e, 550.0f, 1.0f);
    after = bk_env_ad_tick(&e);
    CHECK(after < before, "env_ad legato keeps decaying %g -> %g", before, after);
    bk_env_ad_note_off(&e, 440.0f);
    bk_env_ad_note_off(&e, 550.0f);
    run_ad(&e, 4800);
    bk_env_ad_note_on(&e, 440.0f, 1.0f);   /* fresh note fires again */
    CHECK(near(run_ad(&e, 480), 1.0, 0.01), "env_ad legato fresh note fires");
}

static void test_env_ahd(void) {
    bk_env_ahd e;
    CHECK(bk_env_ahd_init(&e, SR) == BK_OK, "env_ahd init");
    bk_env_ahd_set_param(&e, BK_ENV_AHD_ATTACK, 0.01f);
    bk_env_ahd_set_param(&e, BK_ENV_AHD_DECAY, 0.1f);

    bk_env_ahd_note_on(&e, 220.0f, 1.0f);
    float v = run_ahd(&e, 48000);
    CHECK(v == 1.0f && bk_env_ahd_active(&e), "env_ahd holds at the peak while held (%g)", v);
    bk_env_ahd_note_off(&e, 220.0f);
    v = run_ahd(&e, 2400);
    CHECK(near(v, 0.5, 0.01), "env_ahd decay midpoint after note-off %g", v);
    run_ahd(&e, 2410);
    CHECK(!bk_env_ahd_active(&e), "env_ahd idle after decay");

    /* Note-off during the attack: attack finishes, then decays. */
    bk_env_ahd_note_on(&e, 220.0f, 1.0f);
    run_ahd(&e, 100);
    bk_env_ahd_note_off(&e, 220.0f);
    float peak = 0.0f;
    for (int i = 0; i < 1000; i++) { v = bk_env_ahd_tick(&e); if (v > peak) peak = v; }
    CHECK(near(peak, 1.0, 0.01) && v < peak, "env_ahd short note reaches peak %g then decays", peak);

    /* Gate stays open while any note is held. */
    bk_env_ahd_reset(&e);
    bk_env_ahd_note_on(&e, 220.0f, 1.0f);
    bk_env_ahd_note_on(&e, 330.0f, 1.0f);
    run_ahd(&e, 1000);
    bk_env_ahd_note_off(&e, 220.0f);
    CHECK(run_ahd(&e, 4800) == 1.0f, "env_ahd stays open while a note is held");
    bk_env_ahd_note_off(&e, 330.0f);
    run_ahd(&e, 4810);
    CHECK(!bk_env_ahd_active(&e), "env_ahd releases when the last note ends");

    /* Direct gate. */
    bk_env_ahd_gate(&e, 1, 1.0f);
    CHECK(run_ahd(&e, 2000) == 1.0f, "env_ahd gate on");
    bk_env_ahd_gate(&e, 0, 0.0f);
    run_ahd(&e, 4810);
    CHECK(!bk_env_ahd_active(&e), "env_ahd gate off");
}

static void test_env_adsr(void) {
    bk_env_adsr e;
    CHECK(bk_env_adsr_init(&e, SR) == BK_OK, "env_adsr init");
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_ATTACK, 0.01f);
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_DECAY, 0.1f);
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_SUSTAIN, 0.5f);
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_RELEASE, 0.2f);

    bk_env_adsr_note_on(&e, 440.0f, 1.0f);
    float v = run_adsr(&e, 480);
    CHECK(near(v, 1.0, 0.01), "env_adsr attack peak %g", v);
    v = run_adsr(&e, 2400);
    CHECK(near(v, 0.75, 0.01), "env_adsr decay midpoint %g", v);
    v = run_adsr(&e, 48000);
    CHECK(v == 0.5f, "env_adsr sustain %g", v);
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_SUSTAIN, 0.25f);
    CHECK(bk_env_adsr_tick(&e) == 0.25f, "env_adsr live sustain change");
    bk_env_adsr_note_off(&e, 440.0f);
    v = run_adsr(&e, 4800);
    CHECK(near(v, 0.125, 0.005), "env_adsr release midpoint %g", v);
    run_adsr(&e, 4810);
    CHECK(!bk_env_adsr_active(&e), "env_adsr idle after release");

    /* Release from mid-attack starts at once. */
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_SUSTAIN, 0.5f);
    bk_env_adsr_note_on(&e, 440.0f, 1.0f);
    run_adsr(&e, 240);
    bk_env_adsr_note_off(&e, 440.0f);
    float peak = 0.0f;
    for (int i = 0; i < 2000; i++) { v = bk_env_adsr_tick(&e); if (v > peak) peak = v; }
    CHECK(peak < 0.52f, "env_adsr releases from mid-attack (peak %g)", peak);

    /* Legato vs retrigger with overlapping notes. */
    bk_env_adsr_reset(&e);
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_TRIGGER, BK_ENV_LEGATO);
    bk_env_adsr_note_on(&e, 440.0f, 1.0f);
    run_adsr(&e, 10000);
    bk_env_adsr_note_on(&e, 660.0f, 1.0f);
    bk_env_adsr_note_off(&e, 440.0f);
    v = run_adsr(&e, 240);
    CHECK(v == 0.5f, "env_adsr legato stays at sustain %g", v);
    bk_env_adsr_note_off(&e, 660.0f);
    run_adsr(&e, 9700);
    CHECK(!bk_env_adsr_active(&e), "env_adsr legato releases with the last note");

    bk_env_adsr_set_param(&e, BK_ENV_ADSR_TRIGGER, BK_ENV_RETRIGGER);
    bk_env_adsr_note_on(&e, 440.0f, 1.0f);
    run_adsr(&e, 10000);
    bk_env_adsr_note_on(&e, 660.0f, 1.0f);
    v = run_adsr(&e, 240);
    CHECK(v > 0.6f, "env_adsr retrigger restarts the attack %g", v);

    /* Velocity scales the sustain level too. */
    bk_env_adsr_reset(&e);
    bk_env_adsr_set_param(&e, BK_ENV_ADSR_VELOCITY, 1.0f);
    bk_env_adsr_note_on(&e, 440.0f, 0.5f);
    v = run_adsr(&e, 10000);
    CHECK(v == 0.25f, "env_adsr velocity-scaled sustain %g", v);
}

static void test_env_follower(void) {
    bk_env_follower f;
    CHECK(bk_env_follower_init(&f, SR) == BK_OK, "env_follower init");
    float v = 0.0f;
    for (int i = 0; i < 24000; i++) v = bk_env_follower_tick(&f, sinf(6.2831853f * 220.0f * i / SR));
    CHECK(v > 0.95f, "env_follower 0 dBFS sine -> ~1 (%g)", v);
    float hi = v;
    int n = (int)(0.3f * SR);   /* default fall: one time constant */
    for (int i = 0; i < n; i++) v = bk_env_follower_tick(&f, 0.0f);
    CHECK(near(v, hi * 0.3679, 0.02), "env_follower fall time constant %g", v);

    bk_env_follower_reset(&f);
    float lo = 1.0f, top = 0.0f;
    for (int i = 0; i < 48000; i++) {
        v = bk_env_follower_tick(&f, 0.1f * sinf(6.2831853f * 220.0f * i / SR));
        if (i > 24000) { if (v < lo) lo = v; if (v > top) top = v; }
    }
    CHECK(top > 0.4f && top < 0.52f && lo > 0.3f, "env_follower -20 dBFS -> ~0.5 (%g..%g)", lo, top);

    bk_env_follower_set_param(&f, BK_ENV_FOLLOWER_GAIN, 20.0f);
    for (int i = 0; i < 24000; i++) v = bk_env_follower_tick(&f, 0.1f * sinf(6.2831853f * 220.0f * i / SR));
    CHECK(v > 0.95f, "env_follower gain lifts a quiet source (%g)", v);
    bk_env_follower_set_param(&f, BK_ENV_FOLLOWER_GAIN, 0.0f);

    bk_env_follower_set_param(&f, BK_ENV_FOLLOWER_RESPONSE, BK_ENV_FOLLOWER_LINEAR);
    bk_env_follower_reset(&f);
    for (int i = 0; i < 24000; i++) v = bk_env_follower_tick(&f, 0.5f);
    CHECK(near(v, 0.5, 0.01), "env_follower linear response %g", v);
    bk_env_follower_set_param(&f, BK_ENV_FOLLOWER_RESPONSE, BK_ENV_FOLLOWER_DB);

    bk_env_follower_set_param(&f, BK_ENV_FOLLOWER_INVERT, 1.0f);
    bk_env_follower_reset(&f);
    CHECK(bk_env_follower_tick(&f, 0.0f) == 1.0f, "env_follower inverted rest = 1");
    for (int i = 0; i < 480; i++) v = bk_env_follower_tick(&f, 1.0f);   /* 10 ms */
    CHECK(v < 0.1f, "env_follower inverted dips with the fast rise time (%g)", v);
}

static void test_slew(void) {
    bk_slew s;
    CHECK(bk_slew_init(&s, SR) == BK_OK, "slew init");
    bk_slew_set_param(&s, BK_SLEW_RISE, 0.1f);
    bk_slew_set_param(&s, BK_SLEW_FALL, 1.0f);
    float v = 0.0f;
    for (int i = 0; i < 4800; i++) v = bk_slew_tick(&s, 1.0f);
    CHECK(near(v, 0.95, 0.01), "slew exponential rise ~95%% in the time (%g)", v);
    for (int i = 0; i < 4800; i++) v = bk_slew_tick(&s, 0.0f);
    CHECK(v > 0.65f, "slew slower fall (%g)", v);

    bk_slew_set_param(&s, BK_SLEW_MODE, BK_SLEW_LINEAR);
    bk_slew_reset(&s);
    for (int i = 0; i < 2400; i++) v = bk_slew_tick(&s, 1.0f);
    CHECK(near(v, 0.5, 0.001), "slew linear half-way at half the time (%g)", v);
    for (int i = 0; i < 2400; i++) v = bk_slew_tick(&s, 1.0f);
    CHECK(near(v, 1.0, 1e-6), "slew linear arrives at the time (%g)", v);
    for (int i = 0; i < 24000; i++) v = bk_slew_tick(&s, -1.0f);
    CHECK(near(v, 0.5, 0.001), "slew linear fall rate (%g)", v);

    bk_slew_set_param(&s, BK_SLEW_RISE, 0.0f);
    CHECK(bk_slew_tick(&s, 0.9f) == 0.9f, "slew time 0 passes through");
}

static int count_changes(const float *x, int n) {
    int c = 0;
    for (int i = 1; i < n; i++) if (x[i] != x[i - 1]) c++;
    return c;
}

static void test_sample_hold(void) {
    bk_sample_hold s;
    int n = 96000;
    float *in = (float *)malloc((size_t)n * sizeof(float));
    float *out = (float *)malloc((size_t)n * sizeof(float));
    for (int i = 0; i < n; i++) in[i] = (float)i / (float)n;   /* ramp */

    CHECK(bk_sample_hold_init(&s, SR) == BK_OK, "sample_hold init");
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_RATE, 10.0f);
    bk_sample_hold_process(&s, in, NULL, out, n);
    int c = count_changes(out, n);
    CHECK(c == 20 || c == 19, "sample_hold 10 Hz for 2 s: %d steps", c);
    CHECK(out[0] == in[0] && out[4798] == in[0] && out[4802] >= in[4799] && out[4802] <= in[4801],
          "sample_hold holds the sampled input");

    /* Tempo sync: 1/4 at 120 BPM = 2 Hz. */
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_SYNC, BK_SAMPLE_HOLD_SYNC_1_4);
    bk_sample_hold_reset(&s);
    bk_sample_hold_process(&s, in, NULL, out, n);
    c = count_changes(out, n);
    CHECK(c == 3, "sample_hold 1/4 @ 120 for 2 s: %d steps", c);
    CHECK(out[23999] == in[0] && out[24000] == in[24000], "sample_hold synced on the beat");
    bk_sample_hold_reset(&s);
    bk_sample_hold_sync(&s, 0.99);
    bk_sample_hold_tick(&s, 0.1f, 0.0f);
    float v = 0.0f;
    for (int i = 0; i < 240; i++) v = bk_sample_hold_tick(&s, 0.7f, 0.0f);
    CHECK(v == 0.7f, "sample_hold follows bk_sample_hold_sync (%g)", v);
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_SYNC, BK_SAMPLE_HOLD_SYNC_OFF);

    /* Random source: bipolar, varied, repeatable. */
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_SOURCE, BK_SAMPLE_HOLD_RANDOM);
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_RATE, 100.0f);
    bk_sample_hold_reset(&s);
    bk_sample_hold_process(&s, in, NULL, out, n);
    float lo = 1.0f, hi = -1.0f;
    for (int i = 0; i < n; i++) { if (out[i] < lo) lo = out[i]; if (out[i] > hi) hi = out[i]; }
    CHECK(lo < -0.8f && hi > 0.8f && lo >= -1.0f && hi <= 1.0f, "sample_hold random range %g..%g", lo, hi);

    /* Trigger input. */
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_SOURCE, BK_SAMPLE_HOLD_INPUT);
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_CLOCK, BK_SAMPLE_HOLD_CLOCK_TRIGGER);
    bk_sample_hold_reset(&s);
    float *trig = (float *)calloc((size_t)n, sizeof(float));
    for (int k = 1; k <= 5; k++) for (int i = 0; i < 100; i++) trig[k * 10000 + i] = 1.0f;
    bk_sample_hold_process(&s, in, trig, out, n);
    c = count_changes(out, n);
    CHECK(c == 5 && out[10000] == in[10000], "sample_hold trigger input: %d steps", c);

    /* Notes only. */
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_CLOCK, BK_SAMPLE_HOLD_CLOCK_NOTES);
    bk_sample_hold_reset(&s);
    for (int i = 0; i < 1000; i++) v = bk_sample_hold_tick(&s, 0.3f, 1.0f);
    CHECK(v == 0.3f, "sample_hold samples once at reset");
    for (int i = 0; i < 1000; i++) v = bk_sample_hold_tick(&s, -0.4f, 1.0f);
    CHECK(v == 0.3f, "sample_hold notes-only ignores clock and trigger");
    bk_sample_hold_class.note_on(&s, 440.0f, 1.0f);
    v = bk_sample_hold_tick(&s, -0.4f, 0.0f);
    CHECK(v == -0.4f, "sample_hold note_on samples");

    /* Glide eases toward the new value. */
    bk_sample_hold_set_param(&s, BK_SAMPLE_HOLD_GLIDE, 0.5f);
    bk_sample_hold_trigger(&s);
    v = bk_sample_hold_tick(&s, 0.6f, 0.0f);
    CHECK(v > -0.4f && v < 0.0f, "sample_hold glide eases (%g)", v);

    free(in); free(out); free(trig);
}

static void test_combine(void) {
    bk_combine c;
    CHECK(bk_combine_init(&c, SR) == BK_OK, "combine init");
    struct { int op; float a, b, want; } cases[] = {
        { BK_COMBINE_AVERAGE, 0.6f, -0.2f, 0.2f },
        { BK_COMBINE_SUM, 0.8f, 0.6f, 1.0f },
        { BK_COMBINE_DIFFERENCE, 0.2f, 0.5f, -0.3f },
        { BK_COMBINE_MULTIPLY, 0.5f, -0.5f, -0.25f },
        { BK_COMBINE_MIN, 0.5f, -0.5f, -0.5f },
        { BK_COMBINE_MAX, 0.5f, -0.5f, 0.5f },
        { BK_COMBINE_GREATER, 0.5f, -0.5f, 1.0f },
        { BK_COMBINE_GREATER, -0.5f, 0.5f, 0.0f },
    };
    for (int k = 0; k < (int)(sizeof(cases) / sizeof(cases[0])); k++) {
        bk_combine_set_param(&c, BK_COMBINE_OP, (float)cases[k].op);
        float v = bk_combine_tick(&c, cases[k].a, cases[k].b);
        CHECK(near(v, cases[k].want, 1e-6), "combine op %d: %g", cases[k].op, v);
    }
    bk_combine_set_param(&c, BK_COMBINE_OP, BK_COMBINE_SUM);
    bk_combine_set_param(&c, BK_COMBINE_GAIN_B, -0.5f);
    CHECK(near(bk_combine_tick(&c, 0.5f, 0.4f), 0.3, 1e-6), "combine attenuverter");
    bk_combine_set_param(&c, BK_COMBINE_GAIN_B, 1.0f);

    bk_combine_set_param(&c, BK_COMBINE_OP, BK_COMBINE_SAMPLE_HOLD);
    bk_combine_reset(&c);
    CHECK(bk_combine_tick(&c, 0.7f, 0.0f) == 0.0f, "combine s&h idle");
    CHECK(near(bk_combine_tick(&c, 0.7f, 1.0f), 0.7, 1e-6), "combine s&h samples on b rising");
    CHECK(near(bk_combine_tick(&c, -0.2f, 1.0f), 0.7, 1e-6), "combine s&h holds while b high");
    bk_combine_tick(&c, -0.2f, 0.0f);
    CHECK(near(bk_combine_tick(&c, -0.2f, 0.9f), -0.2, 1e-6), "combine s&h re-arms");
}

static void test_mod_invert(void) {
    bk_mod_invert m;
    CHECK(bk_mod_invert_init(&m, SR) == BK_OK, "mod_invert init");
    CHECK(near(bk_mod_invert_tick(&m, 0.3f), -0.3, 1e-6), "mod_invert bipolar");
    bk_mod_invert_set_param(&m, BK_MOD_INVERT_MODE, BK_MOD_INVERT_UNIPOLAR);
    CHECK(near(bk_mod_invert_tick(&m, 0.2f), 0.8, 1e-6), "mod_invert unipolar");
    bk_mod_invert_set_param(&m, BK_MOD_INVERT_AMOUNT, 0.0f);
    CHECK(near(bk_mod_invert_tick(&m, 0.2f), 0.2, 1e-6), "mod_invert amount 0 passes");
    bk_mod_invert_set_param(&m, BK_MOD_INVERT_MODE, BK_MOD_INVERT_BIPOLAR);
    bk_mod_invert_set_param(&m, BK_MOD_INVERT_AMOUNT, 0.5f);
    CHECK(near(bk_mod_invert_tick(&m, 0.7f), 0.0, 1e-6), "mod_invert half cancels");
}

/* First sample index where x crosses 0.5 upward. */
static int crossing(const float *x, int n) {
    for (int i = 0; i < n; i++) if (x[i] >= 0.5f) return i;
    return -1;
}

static void test_mod_delay(void) {
    const float rates[2] = { 44100.0f, 96000.0f };
    for (int r = 0; r < 2; r++) {
        float sr = rates[r];
        size_t need = bk_mod_delay_memory_size(sr);
        CHECK(need < 400000, "mod_delay memory %zu bytes", need);
        void *mem = malloc(need);
        bk_mod_delay d;
        CHECK(bk_mod_delay_init(&d, sr, mem, need) == BK_OK, "mod_delay init");
        CHECK(bk_mod_delay_max_time(&d) >= 12.0f, "mod_delay max time %g", bk_mod_delay_max_time(&d));
        int n = (int)sr;
        float *in = (float *)malloc((size_t)n * sizeof(float));
        float *o[3];
        for (int t = 0; t < 3; t++) o[t] = (float *)malloc((size_t)n * sizeof(float));
        for (int i = 0; i < n; i++) in[i] = 1.0f;   /* step at t = 0 */

        /* Default: 1/8 at 120 BPM = 0.25 s spacing. */
        bk_mod_delay_process(&d, in, o, n);
        for (int t = 0; t < 3; t++) {
            double at = crossing(o[t], n) / sr;
            CHECK(near(at, 0.25 * (t + 1), 0.0015), "mod_delay @%g tap %d at %g s", sr, t + 1, at);
        }

        bk_mod_delay_set_param(&d, BK_MOD_DELAY_SYNC, BK_MOD_DELAY_SYNC_OFF);
        bk_mod_delay_set_param(&d, BK_MOD_DELAY_TIME, 0.1f);
        bk_mod_delay_reset(&d);
        bk_mod_delay_process(&d, in, o, n);
        for (int t = 0; t < 3; t++) {
            double at = crossing(o[t], n) / sr;
            CHECK(near(at, 0.1 * (t + 1), 0.0015), "mod_delay free tap %d at %g s", t + 1, at);
        }
        CHECK(near(o[2][n - 1], 1.0, 1e-6), "mod_delay passes the level");

        /* A slow sine comes back intact. */
        bk_mod_delay_reset(&d);
        for (int i = 0; i < n; i++) in[i] = sinf(6.2831853f * 2.0f * i / sr);
        bk_mod_delay_process(&d, in, o, n);
        int lag = (int)(0.1 * sr + 0.5);
        double err = 0.0;
        for (int i = lag + 100; i < n; i++) err = fmax(err, fabs(o[0][i] - in[i - lag]));
        CHECK(err < 0.01, "mod_delay sine error %g", err);

        free(in);
        for (int t = 0; t < 3; t++) free(o[t]);
        free(mem);
    }
}

void test_envelopes(void) {
    const bk_unit_class *classes[] = {
        &bk_env_ad_class, &bk_env_ahd_class, &bk_env_adsr_class, &bk_env_follower_class,
        &bk_slew_class, &bk_sample_hold_class, &bk_combine_class, &bk_mod_invert_class,
    };
    for (int i = 0; i < (int)(sizeof(classes) / sizeof(classes[0])); i++)
        bk_test_unit_class(classes[i]);
    bk_test_unit_class(&bk_mod_delay_class);

    test_env_ad();
    test_env_ahd();
    test_env_adsr();
    test_env_follower();
    test_slew();
    test_sample_hold();
    test_combine();
    test_mod_invert();
    test_mod_delay();
}
