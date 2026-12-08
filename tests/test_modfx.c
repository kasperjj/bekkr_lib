/*
 * Behaviour tests for the modulation, stereo and pitch effects batch.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/chorus.h"
#include "bekkr/flanger.h"
#include "bekkr/wobble_dust.h"
#include "bekkr/rotary.h"
#include "bekkr/ring_modulator.h"
#include "bekkr/pitch_shift.h"
#include "bekkr/multitap_delay.h"
#include "bekkr/stereo_spread.h"
#include "bekkr/stereo_width.h"
#include "bekkr/spectral_drift.h"
#include "bekkr/multiband_imager.h"

#define SR 44100.0f
#define TWO_PI_F 6.2831853f

static int rising_zc(const float *x, int n) {
    int c = 0;
    for (int i = 1; i < n; i++)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) c++;
    return c;
}

/* Index of the largest |sample|. */
static int peak_index(const float *x, int n) {
    int at = 0;
    for (int i = 1; i < n; i++)
        if (fabsf(x[i]) > fabsf(x[at])) at = i;
    return at;
}

static void test_chorus(void) {
    /* At 48 kHz the 8 ms base delay is a whole 384 samples. */
    size_t size = bk_chorus_memory_size(48000.0f);
    void *mem = malloc(size);
    bk_chorus c;
    CHECK(bk_chorus_init(&c, 48000.0f, mem, size) == BK_OK, "chorus init");

    /* Depth 0: both taps sit at the 8 ms base delay. */
    bk_chorus_set_param(&c, BK_CHORUS_DEPTH, 0.0f);
    bk_chorus_set_param(&c, BK_CHORUS_MIX, 1.0f);
    static float l[4410], r[4410];
    for (int i = 0; i < 4410; i++) {
        l[i] = r[i] = (i == 0) ? 1.0f : 0.0f;
        bk_chorus_tick(&c, &l[i], &r[i]);
    }
    int at = peak_index(l, 4410);
    CHECK(at == 384, "chorus base delay at %d, want 384", at);
    CHECK(fabsf(l[at] - 1.41421f) < 1e-4f, "chorus two taps sum %g", l[at]);

    /* Mono in, stereo out: the L and R LFOs differ, so the sides decorrelate. */
    bk_chorus_set_param(&c, BK_CHORUS_DEPTH, 0.01f);
    bk_chorus_set_param(&c, BK_CHORUS_RATE, 2.0f);
    bk_chorus_reset(&c);
    double diff = 0.0, energy = 0.0;
    for (int i = 0; i < 44100; i++) {
        float x = sinf(TWO_PI_F * 440.0f * (float)i / 48000.0f) * 0.5f;
        float a = x, b = x;
        bk_chorus_tick(&c, &a, &b);
        if (i > 2000) { diff += (a - b) * (a - b); energy += a * a; }
    }
    CHECK(diff > 0.05 * energy, "chorus stereo decorrelation %g vs %g", diff, energy);
    free(mem);
}

static void test_flanger(void) {
    /* At 48 kHz the 1 ms base delay is a whole 48 samples. */
    size_t size = bk_flanger_memory_size(48000.0f);
    void *mem = malloc(size);
    bk_flanger f;
    CHECK(bk_flanger_init(&f, 48000.0f, mem, size) == BK_OK, "flanger init");
    bk_flanger_set_param(&f, BK_FLANGER_DEPTH, 0.0f);
    bk_flanger_set_param(&f, BK_FLANGER_FEEDBACK, 0.9f);
    bk_flanger_set_param(&f, BK_FLANGER_MIX, 1.0f);
    static float y[441];
    for (int i = 0; i < 441; i++) y[i] = bk_flanger_tick(&f, i == 0 ? 1.0f : 0.0f);
    /* 1 ms comb: echoes at 48, 96, 144 ... samples, each 0.9× the last. */
    CHECK(fabsf(y[48] - 1.0f) < 1e-5f, "flanger first echo %g", y[48]);
    CHECK(fabsf(y[96] - 0.9f) < 1e-5f, "flanger second echo %g", y[96]);
    CHECK(fabsf(y[60]) < 0.01f, "flanger between echoes %g", y[60]);

    /* Negative feedback flips the sign of the second echo. */
    bk_flanger_set_param(&f, BK_FLANGER_FEEDBACK, -0.5f);
    bk_flanger_reset(&f);
    for (int i = 0; i < 441; i++) y[i] = bk_flanger_tick(&f, i == 0 ? 1.0f : 0.0f);
    CHECK(fabsf(y[96] + 0.5f) < 1e-5f, "flanger inverted echo %g", y[96]);
    free(mem);
}

static void test_wobble_dust(void) {
    size_t size = bk_wobble_dust_memory_size(SR);
    void *mem = malloc(size);
    bk_wobble_dust w;
    CHECK(bk_wobble_dust_init(&w, SR, mem, size) == BK_OK, "wobble init");

    CHECK(bk_wobble_dust_class.flags & BK_UNIT_SELF_NOISE, "wobble_dust is self-noise");
    CHECK(bk_wobble_dust_get_param(&w, BK_WOBBLE_DUST_DUST) == 0.3f, "dust default 0.3");

    /* No wobble, no dust: a clean 12 ms delay. */
    bk_wobble_dust_set_param(&w, BK_WOBBLE_DUST_DUST, 0.0f);
    bk_wobble_dust_set_param(&w, BK_WOBBLE_DUST_WOBBLE, 0.0f);
    bk_wobble_dust_set_param(&w, BK_WOBBLE_DUST_MIX, 1.0f);
    static float y[44100];
    for (int i = 0; i < 2000; i++) y[i] = bk_wobble_dust_tick(&w, i == 0 ? 1.0f : 0.0f);
    int at = peak_index(y, 2000);
    CHECK(abs(at - 529) <= 1, "wobble base delay at %d, want 529", at);

    /* Full wobble shifts that delay around over time. */
    bk_wobble_dust_set_param(&w, BK_WOBBLE_DUST_WOBBLE, 1.0f);
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 44100 * 2; i++) {
        bk_wobble_dust_tick(&w, 0.0f);
        float off = (float)(w.walk * w.swing_len);
        if (i > 4410) { lo = fminf(lo, off); hi = fmaxf(hi, off); }
    }
    CHECK(hi - lo > 50.0f, "wobble swing %g samples", hi - lo);

    /* Dust crackles on silence; reset makes it repeatable. */
    bk_wobble_dust_set_param(&w, BK_WOBBLE_DUST_DUST, 1.0f);
    float runs[2][2000];
    for (int k = 0; k < 2; k++) {
        bk_wobble_dust_reset(&w);
        for (int i = 0; i < 44100; i++) y[i] = bk_wobble_dust_tick(&w, 0.0f);
        int clicks = 0;
        for (int i = 0; i < 44100; i++) if (y[i] != 0.0f) clicks++;
        CHECK(clicks > 60 && clicks < 300, "dust clicks/s %d (want ~132)", clicks);
        memcpy(runs[k], y, sizeof(runs[k]));
    }
    CHECK(memcmp(runs[0], runs[1], sizeof(runs[0])) == 0, "dust repeatable after reset");

    /* Seeds: same seed same crackle, another seed another. */
    float seeded[3][2000];
    const uint32_t seeds[3] = { 99u, 99u, 100u };
    for (int k = 0; k < 3; k++) {
        bk_wobble_dust_seed(&w, seeds[k]);
        bk_wobble_dust_reset(&w);
        for (int i = 0; i < 2000; i++) seeded[k][i] = bk_wobble_dust_tick(&w, 0.0f);
    }
    CHECK(memcmp(seeded[0], seeded[1], sizeof(seeded[0])) == 0, "dust seed repeatable");
    CHECK(memcmp(seeded[0], seeded[2], sizeof(seeded[0])) != 0, "dust seed changes crackle");
    free(mem);
}

static void test_rotary(void) {
    size_t size = bk_rotary_memory_size(SR);
    void *mem = malloc(size);
    bk_rotary r;
    CHECK(bk_rotary_init(&r, SR, mem, size) == BK_OK, "rotary init");
    bk_rotary_set_param(&r, BK_ROTARY_DEPTH, 0.0f);
    bk_rotary_set_param(&r, BK_ROTARY_MIX, 1.0f);
    static float y[44100];
    for (int i = 0; i < 2000; i++) y[i] = bk_rotary_tick(&r, i == 0 ? 1.0f : 0.0f);
    int at = peak_index(y, 2000);
    CHECK(abs(at - 662) <= 1, "rotary base delay at %d, want 662", at);

    /* Full depth at 4 Hz: tremolo swings the level by about ±40 %. */
    bk_rotary_set_param(&r, BK_ROTARY_DEPTH, 1.0f);
    bk_rotary_set_param(&r, BK_ROTARY_SPEED, 4.0f);
    bk_rotary_reset(&r);
    for (int i = 0; i < 44100; i++)
        y[i] = bk_rotary_tick(&r, sinf(TWO_PI_F * 1000.0f * (float)i / SR));
    float lo = 1e9f, hi = 0.0f;
    for (int blk = 2; blk < 40; blk++) {   /* 2.5 ms blocks of 110 samples */
        float pk = 0.0f;
        for (int i = blk * 1100; i < blk * 1100 + 110; i++) pk = fmaxf(pk, fabsf(y[i]));
        lo = fminf(lo, pk); hi = fmaxf(hi, pk);
    }
    CHECK(hi > 1.25f && lo < 0.75f, "rotary tremolo %g .. %g", lo, hi);
    free(mem);
}

static void test_ring_modulator(void) {
    bk_ring_modulator m;
    CHECK(bk_ring_modulator_init(&m, SR) == BK_OK, "ring init");
    bk_ring_modulator_set_param(&m, BK_RING_MODULATOR_FREQUENCY, 100.0f);
    /* 1 kHz × 100 Hz sine → 900 + 1100 Hz; nothing left at 1 kHz. */
    double c1000s = 0, c1000c = 0, c1100s = 0, c1100c = 0;
    for (int i = 0; i < 44100; i++) {
        double t = (double)i / SR;
        float y = bk_ring_modulator_tick(&m, (float)sin(6.283185307 * 1000.0 * t));
        c1000s += y * sin(6.283185307 * 1000.0 * t);
        c1000c += y * cos(6.283185307 * 1000.0 * t);
        c1100s += y * sin(6.283185307 * 1100.0 * t);
        c1100c += y * cos(6.283185307 * 1100.0 * t);
    }
    double a1000 = sqrt(c1000s * c1000s + c1000c * c1000c) * 2.0 / 44100.0;
    double a1100 = sqrt(c1100s * c1100s + c1100c * c1100c) * 2.0 / 44100.0;
    CHECK(a1000 < 0.01, "ring carrier suppressed: %g at 1 kHz", a1000);
    CHECK(fabs(a1100 - 0.5) < 0.02, "ring sideband 1.1 kHz amplitude %g", a1100);

    /* Mix 0 is dry. */
    bk_ring_modulator_set_param(&m, BK_RING_MODULATOR_MIX, 0.0f);
    CHECK(bk_ring_modulator_tick(&m, 0.25f) == 0.25f, "ring dry at mix 0");

    /* Square carrier at 1 Hz is a hard ±1 chop. */
    bk_ring_modulator_set_param(&m, BK_RING_MODULATOR_MIX, 1.0f);
    bk_ring_modulator_set_param(&m, BK_RING_MODULATOR_WAVEFORM, BK_RING_MODULATOR_SQUARE);
    bk_ring_modulator_set_param(&m, BK_RING_MODULATOR_FREQUENCY, 1.0f);
    bk_ring_modulator_reset(&m);
    float a = 0, b = 0;
    for (int i = 0; i < 44100; i++) {
        float y = bk_ring_modulator_tick(&m, 0.5f);
        if (i == 11025) a = y;
        if (i == 33075) b = y;
    }
    CHECK(a == 0.5f && b == -0.5f, "ring square chop %g %g", a, b);
}

static void test_pitch_shift(void) {
    size_t size = bk_pitch_shift_memory_size(SR);
    void *mem = malloc(size);
    bk_pitch_shift p;
    CHECK(bk_pitch_shift_init(&p, SR, mem, size) == BK_OK, "pitch init");
    bk_pitch_shift_set_param(&p, BK_PITCH_SHIFT_MIX, 1.0f);
    static float y[44100];
    const float shifts[3] = { 12.0f, -12.0f, 7.0f };
    const int want[3] = { 880, 220, 659 };
    for (int k = 0; k < 3; k++) {
        bk_pitch_shift_set_param(&p, BK_PITCH_SHIFT_SHIFT, shifts[k]);
        bk_pitch_shift_reset(&p);
        for (int i = 0; i < 44100; i++)
            y[i] = bk_pitch_shift_tick(&p, 0.5f * sinf(TWO_PI_F * 440.0f * (float)i / SR));
        /* Count over the last half second. */
        int zc = rising_zc(y + 22050, 22050) * 2;
        CHECK(abs(zc - want[k]) <= want[k] / 25, "pitch shift %g st: %d Hz, want %d",
              shifts[k], zc, want[k]);
    }
    free(mem);
}

static void test_multitap_delay(void) {
    size_t size = bk_multitap_delay_memory_size(SR, 2.0f);
    void *mem = malloc(size);
    bk_multitap_delay d;
    CHECK(bk_multitap_delay_init(&d, SR, mem, size) == BK_OK, "mtap init");
    CHECK(fabsf(bk_multitap_delay_max_time(&d) - 2.0f) < 0.001f, "mtap max time");
    const float times[3] = { 0.1f, 0.2f, 0.3f }, pans[3] = { -1.0f, 1.0f, 0.0f };
    for (int i = 0; i < 3; i++) {
        bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_TIME1 + 3 * i, times[i]);
        bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_PAN1 + 3 * i, pans[i]);
        bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_FILTER1 + 3 * i, 0.0f);
    }
    bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_FEEDBACK, 0.0f);
    bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_MIX, 1.0f);
    static float l[17640], r[17640];
    for (int i = 0; i < 17640; i++) {
        l[i] = r[i] = (i == 0) ? 1.0f : 0.0f;
        bk_multitap_delay_tick(&d, &l[i], &r[i]);
    }
    const float g = 0.57735f;
    CHECK(fabsf(l[4410] - g) < 0.01f && fabsf(r[4410]) < 1e-6f,
          "mtap tap 1 hard left: %g %g", l[4410], r[4410]);
    CHECK(fabsf(r[8820] - g) < 0.01f && fabsf(l[8820]) < 1e-6f,
          "mtap tap 2 hard right: %g %g", l[8820], r[8820]);
    CHECK(fabsf(l[13230] - g * 0.7071f) < 0.01f && fabsf(r[13230] - l[13230]) < 1e-6f,
          "mtap tap 3 center: %g %g", l[13230], r[13230]);

    /* A lowpassed tap loses its high end. */
    bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_FILTER1, -0.9f);
    bk_multitap_delay_reset(&d);
    double e_hi = 0.0;
    for (int i = 0; i < 17640; i++) {
        float x = (i & 1) ? 0.5f : -0.5f;   /* Nyquist tone */
        float a = x, b = x;
        bk_multitap_delay_tick(&d, &a, &b);
        if (i > 4410 + 100 && i < 8820) e_hi += (double)a * a;
    }
    CHECK(e_hi / 4300.0 < 1e-4, "mtap lowpass tap at Nyquist: mean power %g", e_hi / 4300.0);

    /* Feedback repeats the pattern: tap 1 (hard left) echoes itself at
     * 2 × 0.1 s, where the left channel was silent without feedback. */
    bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_FILTER1, 0.0f);
    bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_FEEDBACK, 1.0f);
    bk_multitap_delay_reset(&d);
    float late = 0.0f;
    for (int i = 0; i < 17640; i++) {
        float a = (i == 0) ? 1.0f : 0.0f, b = a;
        bk_multitap_delay_tick(&d, &a, &b);
        if (i > 8820 - 50 && i < 8820 + 50) late = fmaxf(late, fabsf(a));
    }
    CHECK(late > 0.05f, "mtap feedback repeat %g", late);
    free(mem);
}

static void test_stereo_spread(void) {
    size_t size = bk_stereo_spread_memory_size(SR);
    void *mem = malloc(size);
    bk_stereo_spread s;
    CHECK(bk_stereo_spread_init(&s, SR, mem, size) == BK_OK, "spread init");
    bk_stereo_spread_set_param(&s, BK_STEREO_SPREAD_AMOUNT, 1.0f);
    double side = 0.0, mid = 0.0, mono_err = 0.0;
    for (int i = 0; i < 44100; i++) {
        float x = 0.5f * bk_test_noise();
        float l = x, r = x;
        bk_stereo_spread_tick(&s, &l, &r);
        mono_err = fmax(mono_err, fabs(((double)l + r) - 2.0 * x));
        side += (double)(l - r) * (l - r);
        mid += (double)(l + r) * (l + r);
    }
    CHECK(mono_err < 1e-6, "spread folds to mono exactly (err %g)", mono_err);
    CHECK(side > 0.05 * mid, "spread creates width: side %g mid %g", side, mid);

    /* Bass lock: a 40 Hz tone gets almost no width. */
    bk_stereo_spread_set_param(&s, BK_STEREO_SPREAD_BASS, 500.0f);
    bk_stereo_spread_reset(&s);
    side = mid = 0.0;
    for (int i = 0; i < 44100; i++) {
        float x = 0.5f * sinf(TWO_PI_F * 40.0f * (float)i / SR);
        float l = x, r = x;
        bk_stereo_spread_tick(&s, &l, &r);
        if (i > 4410) { side += (double)(l - r) * (l - r); mid += (double)(l + r) * (l + r); }
    }
    CHECK(side < 0.01 * mid, "spread bass lock: side %g mid %g", side, mid);
    free(mem);
}

static void test_stereo_width(void) {
    bk_stereo_width w;
    CHECK(bk_stereo_width_init(&w, SR) == BK_OK, "width init");
    float l = 0.8f, r = 0.2f;
    bk_stereo_width_tick(&w, &l, &r);
    CHECK(fabsf(l - 0.8f) < 1e-6f && fabsf(r - 0.2f) < 1e-6f, "width 1 is transparent");

    bk_stereo_width_set_param(&w, BK_STEREO_WIDTH_WIDTH, 0.0f);
    l = 0.8f; r = 0.2f;
    bk_stereo_width_tick(&w, &l, &r);
    CHECK(fabsf(l - 0.5f) < 1e-6f && fabsf(r - 0.5f) < 1e-6f, "width 0 is mono");

    bk_stereo_width_set_param(&w, BK_STEREO_WIDTH_WIDTH, 2.0f);
    l = 0.8f; r = 0.2f;
    bk_stereo_width_tick(&w, &l, &r);
    CHECK(fabsf(l - 1.1f) < 1e-6f && fabsf(r + 0.1f) < 1e-6f, "width 2 doubles side");

    /* Mono bass removes out-of-phase lows but keeps out-of-phase highs. */
    bk_stereo_width_set_param(&w, BK_STEREO_WIDTH_WIDTH, 1.0f);
    bk_stereo_width_set_param(&w, BK_STEREO_WIDTH_BASS_MONO, 1.0f);
    double out[2];
    const float freqs[2] = { 30.0f, 8000.0f };
    for (int k = 0; k < 2; k++) {
        bk_stereo_width_reset(&w);
        out[k] = 0.0;
        for (int i = 0; i < 44100; i++) {
            float x = 0.5f * sinf(TWO_PI_F * freqs[k] * (float)i / SR);
            float a = x, b = -x;
            bk_stereo_width_tick(&w, &a, &b);
            if (i > 22050) out[k] = fmax(out[k], fabs(a));
        }
    }
    CHECK(out[0] < 0.15, "width mono bass at 30 Hz: %g", out[0]);
    CHECK(out[1] > 0.45, "width keeps 8 kHz side: %g", out[1]);
}

static void test_spectral_drift(void) {
    bk_spectral_drift d;
    CHECK(bk_spectral_drift_init(&d, SR) == BK_OK, "drift init");
    /* All bands pinned: equal-power center, L = R = mono / √2. */
    for (int b = 0; b < BK_SPECTRAL_DRIFT_BANDS; b++)
        bk_spectral_drift_set_param(&d, BK_SPECTRAL_DRIFT_BAND1 + b, 0.0f);
    double err = 0.0;
    for (int i = 0; i < 4410; i++) {
        float x = 0.5f * bk_test_noise(), y = 0.5f * bk_test_noise();
        float l = x, r = y;
        bk_spectral_drift_tick(&d, &l, &r);
        double want = (x + y) * 0.5 * 0.70710678;
        err = fmax(err, fmax(fabs(l - want), fabs(r - want)));
    }
    CHECK(err < 1e-5, "drift pinned bands are centered (err %g)", err);

    /* Full swing on a 640 Hz tone at a fast rate: it moves left and right. */
    for (int b = 0; b < BK_SPECTRAL_DRIFT_BANDS; b++)
        bk_spectral_drift_set_param(&d, BK_SPECTRAL_DRIFT_BAND1 + b, 1.0f);
    bk_spectral_drift_set_param(&d, BK_SPECTRAL_DRIFT_RATE, 0.5f);
    bk_spectral_drift_reset(&d);
    double bal_min = 1e9, bal_max = -1e9, el = 0, er = 0;
    for (int i = 0; i < 88200; i++) {
        float x = 0.5f * sinf(TWO_PI_F * 640.0f * (float)i / SR);
        float l = x, r = x;
        bk_spectral_drift_tick(&d, &l, &r);
        el += l * l; er += r * r;
        if (i % 2205 == 2204) {   /* 50 ms windows */
            double bal = (el - er) / (el + er + 1e-12);
            if (i > 4410) { bal_min = fmin(bal_min, bal); bal_max = fmax(bal_max, bal); }
            el = er = 0;
        }
    }
    CHECK(bal_min < -0.5 && bal_max > 0.5, "drift pans %g .. %g", bal_min, bal_max);
}

static void test_multiband_imager(void) {
    bk_multiband_imager m;
    CHECK(bk_multiband_imager_init(&m, SR) == BK_OK, "imager init");
    bk_multiband_imager_set_param(&m, BK_MULTIBAND_IMAGER_WIDTH_LOW, 0.0f);
    /* Out-of-phase stereo at 50 Hz vanishes; at 8 kHz it stays. */
    const float freqs[2] = { 50.0f, 8000.0f };
    double side[2];
    for (int k = 0; k < 2; k++) {
        bk_multiband_imager_reset(&m);
        side[k] = 0.0;
        for (int i = 0; i < 44100; i++) {
            float x = 0.5f * sinf(TWO_PI_F * freqs[k] * (float)i / SR);
            float l = x, r = -x;
            bk_multiband_imager_tick(&m, &l, &r);
            if (i > 22050) side[k] = fmax(side[k], fabs(l - r) * 0.5);
        }
    }
    CHECK(side[0] < 0.05, "imager mono lows: side %g", side[0]);
    CHECK(side[1] > 0.45, "imager keeps highs: side %g", side[1]);

    /* All widths at 1: flat magnitude (crossovers sum to an allpass). */
    bk_multiband_imager_set_param(&m, BK_MULTIBAND_IMAGER_WIDTH_LOW, 1.0f);
    const float probe[3] = { 100.0f, 630.0f, 5000.0f };
    for (int k = 0; k < 3; k++) {
        bk_multiband_imager_reset(&m);
        double pk = 0.0;
        for (int i = 0; i < 44100; i++) {
            float x = 0.5f * sinf(TWO_PI_F * probe[k] * (float)i / SR);
            float l = x, r = x;
            bk_multiband_imager_tick(&m, &l, &r);
            if (i > 22050) pk = fmax(pk, fabs(l));
        }
        CHECK(fabs(pk - 0.5) < 0.01, "imager flat at %g Hz: peak %g", probe[k], pk);
    }
}

void test_modfx(void) {
    bk_test_unit_class(&bk_chorus_class);
    bk_test_unit_class(&bk_flanger_class);
    bk_test_unit_class(&bk_wobble_dust_class);
    bk_test_unit_class(&bk_rotary_class);
    bk_test_unit_class(&bk_ring_modulator_class);
    bk_test_unit_class(&bk_pitch_shift_class);
    bk_test_unit_class(&bk_multitap_delay_class);
    bk_test_unit_class(&bk_stereo_spread_class);
    bk_test_unit_class(&bk_stereo_width_class);
    bk_test_unit_class(&bk_spectral_drift_class);
    bk_test_unit_class(&bk_multiband_imager_class);

    test_chorus();
    test_flanger();
    test_wobble_dust();
    test_rotary();
    test_ring_modulator();
    test_pitch_shift();
    test_multitap_delay();
    test_stereo_spread();
    test_stereo_width();
    test_spectral_drift();
    test_multiband_imager();
}
