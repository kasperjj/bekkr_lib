/*
 * Tests for the drum voices: kick, snare, hat, rim, clap.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"
#include "bekkr/kick.h"
#include "bekkr/snare.h"
#include "bekkr/hat.h"
#include "bekkr/rim.h"
#include "bekkr/clap.h"

#define SR 48000
static float g_buf[SR * 2];

static int zero_crossings(const float *x, int n) {
    int count = 0;
    for (int i = 1; i < n; i++)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) count++;
    return count;
}

static float peak_of(const float *x, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) p = fmaxf(p, fabsf(x[i]));
    return p;
}

static double rms_of(const float *x, int n) {
    double acc = 0.0;
    for (int i = 0; i < n; i++) acc += (double)x[i] * x[i];
    return sqrt(acc / n);
}

static void test_kick(void) {
    bk_kick k;
    CHECK(bk_kick_init(&k, (float)SR) == BK_OK, "kick init");
    bk_kick_process(&k, g_buf, 1000);
    CHECK(peak_of(g_buf, 1000) == 0.0f, "kick silent before trigger");

    /* No sweep, pure sine: pitch = tune, starts at phase 0. */
    bk_kick_set_param(&k, BK_KICK_PITCH_SWEEP, 0.0f);
    bk_kick_set_param(&k, BK_KICK_SHAPE, 0.0f);
    bk_kick_set_param(&k, BK_KICK_TUNE, 100.0f);
    bk_kick_set_param(&k, BK_KICK_DECAY, 2.0f);
    bk_kick_trigger(&k, 1.0f);
    bk_kick_process(&k, g_buf, SR);
    CHECK(g_buf[0] == 0.0f, "kick starts at zero phase");
    int zc = zero_crossings(g_buf, SR);
    CHECK(abs(zc - 100) <= 1, "kick pitch: %d cycles, want 100", zc);

    /* Sweep raises the early pitch: more cycles in the first 30 ms. */
    bk_kick_set_param(&k, BK_KICK_PITCH_SWEEP, 36.0f);
    bk_kick_trigger(&k, 1.0f);
    bk_kick_process(&k, g_buf, SR / 2);
    int swept = zero_crossings(g_buf, SR / 2);
    CHECK(swept > 60, "kick sweep: %d cycles in 0.5 s (no sweep would be 50)", swept);

    /* Decay is a time constant: level falls to 1/e after `decay` s. */
    bk_kick_set_param(&k, BK_KICK_PITCH_SWEEP, 0.0f);
    bk_kick_set_param(&k, BK_KICK_DECAY, 0.1f);
    bk_kick_trigger(&k, 0.5f);
    bk_kick_process(&k, g_buf, SR / 2);
    float early = peak_of(g_buf, 480);
    float at_tau = peak_of(g_buf + 4800 - 240, 480);
    CHECK(fabsf(early - 0.5f) < 0.02f, "kick velocity peak %g", early);
    CHECK(fabsf(at_tau / early - 0.3679f) < 0.03f, "kick decay ratio %g", at_tau / early);

    /* Through the generic class, note_on fires regardless of frequency. */
    bk_kick_reset(&k);
    bk_kick_class.note_on(&k, 10000.0f, 1.0f);
    bk_kick_process(&k, g_buf, 4800);
    CHECK(peak_of(g_buf, 4800) > 0.9f, "kick note_on fires");
}

static void test_snare(void) {
    bk_snare s;
    CHECK(bk_snare_init(&s, (float)SR) == BK_OK, "snare init");

    /* All tone, no sweeps, open filter: a sine at `tune`. */
    bk_snare_set_param(&s, BK_SNARE_NOISE, 0.0f);
    bk_snare_set_param(&s, BK_SNARE_SHAPE, 0.0f);
    bk_snare_set_param(&s, BK_SNARE_PITCH_SWEEP, 0.0f);
    bk_snare_set_param(&s, BK_SNARE_FILTER_SWEEP, 0.0f);
    bk_snare_set_param(&s, BK_SNARE_CUTOFF, 12000.0f);
    bk_snare_set_param(&s, BK_SNARE_TUNE, 200.0f);
    bk_snare_set_param(&s, BK_SNARE_DECAY, 1.5f);
    bk_snare_trigger(&s, 1.0f);
    bk_snare_process(&s, g_buf, SR);
    int zc = zero_crossings(g_buf, SR);
    CHECK(abs(zc - 200) <= 2, "snare tone pitch: %d cycles, want 200", zc);

    /* Low cutoff attenuates noise strongly. */
    bk_snare_set_param(&s, BK_SNARE_NOISE, 1.0f);
    bk_snare_set_param(&s, BK_SNARE_DECAY, 1.5f);
    bk_snare_reset(&s);
    bk_snare_trigger(&s, 1.0f);
    bk_snare_process(&s, g_buf, 4800);
    double open = rms_of(g_buf, 4800);
    bk_snare_set_param(&s, BK_SNARE_CUTOFF, 200.0f);
    bk_snare_reset(&s);
    bk_snare_trigger(&s, 1.0f);
    bk_snare_process(&s, g_buf, 4800);
    double closed = rms_of(g_buf, 4800);
    CHECK(closed < 0.25 * open, "snare lowpass: %g vs %g", closed, open);

    /* Repeatable after reset; different seed differs. */
    static float a[4800];
    bk_snare_set_param(&s, BK_SNARE_CUTOFF, 5000.0f);
    bk_snare_reset(&s);
    bk_snare_trigger(&s, 1.0f);
    bk_snare_process(&s, a, 4800);
    bk_snare_reset(&s);
    bk_snare_trigger(&s, 1.0f);
    bk_snare_process(&s, g_buf, 4800);
    CHECK(memcmp(a, g_buf, sizeof(a)) == 0, "snare reset is repeatable");
    bk_snare_seed(&s, 777u);
    bk_snare_reset(&s);
    bk_snare_trigger(&s, 1.0f);
    bk_snare_process(&s, g_buf, 4800);
    CHECK(memcmp(a, g_buf, sizeof(a)) != 0, "snare seed changes noise");

    /* Amp envelope ends the hit. */
    bk_snare_set_param(&s, BK_SNARE_DECAY, 0.05f);
    bk_snare_trigger(&s, 1.0f);
    bk_snare_process(&s, g_buf, SR);
    CHECK(peak_of(g_buf + SR / 2, SR / 2) == 0.0f, "snare goes silent");
}

/* RMS of a fully noise hat hit at `sr` over its first 20 ms. */
static double hat_noise_rms(float sr) {
    bk_hat h;
    bk_hat_init(&h, sr);
    bk_hat_set_param(&h, BK_HAT_NOISE, 1.0f);
    bk_hat_set_param(&h, BK_HAT_DECAY, 1.5f);
    bk_hat_trigger(&h, 1.0f);
    int n = (int)(0.02f * sr);
    bk_hat_process(&h, g_buf, n);
    return rms_of(g_buf, n);
}

static void test_hat(void) {
    bk_hat h;
    CHECK(bk_hat_init(&h, (float)SR) == BK_OK, "hat init");

    /* Closed vs open: late energy only with a long decay. */
    bk_hat_set_param(&h, BK_HAT_DECAY, 0.02f);
    bk_hat_trigger(&h, 1.0f);
    bk_hat_process(&h, g_buf, SR / 2);
    float early = peak_of(g_buf, 960);
    float closed_late = peak_of(g_buf + 9600, 4800);
    bk_hat_set_param(&h, BK_HAT_DECAY, 0.5f);
    bk_hat_trigger(&h, 1.0f);
    bk_hat_process(&h, g_buf, SR / 2);
    float open_late = peak_of(g_buf + 9600, 4800);
    CHECK(early > 0.1f && early < 1.01f, "hat level %g", early);
    CHECK(closed_late < 0.001f, "closed hat tail %g", closed_late);
    CHECK(open_late > 0.2f * early, "open hat tail %g", open_late);

    /* Phases keep running across triggers: two hits differ. */
    static float a[960];
    bk_hat_reset(&h);
    bk_hat_trigger(&h, 1.0f);
    bk_hat_process(&h, a, 960);
    bk_hat_trigger(&h, 1.0f);
    bk_hat_process(&h, g_buf, 960);
    CHECK(memcmp(a, g_buf, sizeof(a)) != 0, "hat retrigger keeps phases");

    /* Highpass removes low content: a low-tuned stack with a high HP is
     * quieter than with a low HP. */
    bk_hat_set_param(&h, BK_HAT_TUNE, -12.0f);
    bk_hat_set_param(&h, BK_HAT_TONE, 1000.0f);
    bk_hat_set_param(&h, BK_HAT_HIGHPASS, 200.0f);
    bk_hat_reset(&h);
    bk_hat_trigger(&h, 1.0f);
    bk_hat_process(&h, g_buf, 4800);
    double lo = rms_of(g_buf, 4800);
    bk_hat_set_param(&h, BK_HAT_HIGHPASS, 8000.0f);
    bk_hat_reset(&h);
    bk_hat_trigger(&h, 1.0f);
    bk_hat_process(&h, g_buf, 4800);
    double hi = rms_of(g_buf, 4800);
    CHECK(hi < 0.5 * lo, "hat highpass: %g vs %g", hi, lo);

    /* Filtered noise level does not depend on the sample rate. */
    double r44 = hat_noise_rms(44100.0f), r96 = hat_noise_rms(96000.0f);
    CHECK(fabs(20.0 * log10(r96 / r44)) < 1.0, "hat noise level 44.1k %g vs 96k %g", r44, r96);
}

static void test_rim(void) {
    bk_rim r;
    CHECK(bk_rim_init(&r, (float)SR) == BK_OK, "rim init");

    /* Body only: two sines at tune and tune + 7 Hz. */
    bk_rim_set_param(&r, BK_RIM_CLICK, 0.0f);
    bk_rim_set_param(&r, BK_RIM_BODY, 1.0f);
    bk_rim_set_param(&r, BK_RIM_TUNE, 1000.0f);
    bk_rim_set_param(&r, BK_RIM_DECAY, 0.3f);
    bk_rim_trigger(&r, 1.0f);
    bk_rim_process(&r, g_buf, 9600);   /* 0.2 s */
    int zc = zero_crossings(g_buf, 9600);
    CHECK(abs(zc - 201) <= 2, "rim pitch: %d cycles in 0.2 s, want ~201", zc);

    /* Click only: energy confined to the first few ms. */
    bk_rim_set_param(&r, BK_RIM_CLICK, 1.0f);
    bk_rim_set_param(&r, BK_RIM_BODY, 0.0f);
    bk_rim_trigger(&r, 1.0f);
    bk_rim_process(&r, g_buf, 4800);
    double head = rms_of(g_buf, 240), late = rms_of(g_buf + 1440, 240);
    CHECK(head > 0.2 && late < 0.01 * head, "rim click envelope %g -> %g", head, late);

    /* Decay ends the hit. */
    bk_rim_set_param(&r, BK_RIM_DECAY, 0.01f);
    bk_rim_trigger(&r, 1.0f);
    bk_rim_process(&r, g_buf, SR / 4);
    CHECK(peak_of(g_buf + SR / 8, SR / 8) == 0.0f, "rim goes silent");
}

static void test_clap(void) {
    bk_clap c;
    CHECK(bk_clap_init(&c, (float)SR) == BK_OK, "clap init");

    /* Even bursts at 0, 9, 19 and 31 ms. */
    bk_clap_set_param(&c, BK_CLAP_SPREAD, 0.0f);
    bk_clap_set_param(&c, BK_CLAP_TAIL, 0.0f);
    bk_clap_trigger(&c, 1.0f);
    CHECK(c.burst_times[1] == 432 && c.burst_times[2] == 912 && c.burst_times[3] == 1488,
          "clap burst times %d %d %d", c.burst_times[1], c.burst_times[2], c.burst_times[3]);

    /* Each burst jumps the level up: averaged over many hits, the 3 ms
     * after an onset is louder than the 3 ms before it. */
    double after[4] = { 0 }, before[4] = { 0 };
    for (int hit = 0; hit < 64; hit++) {
        bk_clap_trigger(&c, 1.0f);
        bk_clap_process(&c, g_buf, 2400);
        for (int b = 0; b < 4; b++) {
            int on = c.burst_times[b];
            after[b] += rms_of(g_buf + on, 144);
            if (on >= 144) before[b] += rms_of(g_buf + on - 144, 144);
        }
    }
    CHECK(before[0] == 0.0 && after[0] > 0.0, "clap first burst");
    for (int b = 1; b < 4; b++)
        CHECK(after[b] > 1.5 * before[b], "clap burst %d: %g vs %g", b, after[b], before[b]);
    bk_clap_trigger(&c, 1.0f);
    bk_clap_process(&c, g_buf, SR / 2);
    double dry_tail = rms_of(g_buf + 4800, 4800);

    /* Tail adds a lasting wash. */
    bk_clap_set_param(&c, BK_CLAP_TAIL, 1.0f);
    bk_clap_trigger(&c, 1.0f);
    bk_clap_process(&c, g_buf, SR / 2);
    double wet_tail = rms_of(g_buf + 4800, 4800);
    CHECK(wet_tail > 10.0 * dry_tail && wet_tail > 0.05, "clap tail %g vs %g", wet_tail, dry_tail);

    /* Spread jitters the timing. */
    bk_clap_set_param(&c, BK_CLAP_SPREAD, 1.0f);
    int moved = 0;
    for (int t = 0; t < 8; t++) {
        bk_clap_trigger(&c, 1.0f);
        if (c.burst_times[3] != 1488) moved = 1;
    }
    CHECK(moved, "clap spread moves bursts");
}

/* active: idle at rest, busy right after a hit, idle once the hit has
 * decayed (and then exactly silent), busy again on the next hit. */
static void check_drum_active(const bk_unit_class *cls) {
    void *u = bk_unit_new(cls, (float)SR);
    float *out[1] = { g_buf };
    CHECK(cls->active && !cls->active(u), "%s: idle before any hit", cls->id);
    cls->note_on(u, 0.0f, 1.0f);
    CHECK(cls->active(u), "%s: active right after trigger", cls->id);
    cls->process(u, NULL, out, 256);
    CHECK(cls->active(u) && peak_of(g_buf, 256) > 0.01f, "%s: sounding after trigger", cls->id);
    int idle_ms = -1;
    for (int ms = 0; ms < 10000 && idle_ms < 0; ms++) {
        cls->process(u, NULL, out, SR / 1000);
        if (!cls->active(u)) idle_ms = ms;
    }
    CHECK(idle_ms > 0, "%s: goes idle after the hit decays", cls->id);
    cls->process(u, NULL, out, SR / 2);
    CHECK(peak_of(g_buf, SR / 2) == 0.0f, "%s: silent once idle", cls->id);
    cls->note_on(u, 0.0f, 0.5f);
    CHECK(cls->active(u), "%s: retrigger wakes it", cls->id);
    bk_unit_free(u);
}

void test_drums(void) {
    bk_test_unit_class(&bk_kick_class);
    bk_test_unit_class(&bk_snare_class);
    bk_test_unit_class(&bk_hat_class);
    bk_test_unit_class(&bk_rim_class);
    bk_test_unit_class(&bk_clap_class);
    test_kick();
    test_snare();
    test_hat();
    test_rim();
    test_clap();
    check_drum_active(&bk_kick_class);
    check_drum_active(&bk_snare_class);
    check_drum_active(&bk_hat_class);
    check_drum_active(&bk_rim_class);
    check_drum_active(&bk_clap_class);
}
