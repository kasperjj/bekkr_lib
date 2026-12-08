/*
 * Voice batch tests: generic contract plus behavioural checks for the
 * oscillators, FM voice, noise and the physical models.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/supersaw.h"
#include "bekkr/sub_osc.h"
#include "bekkr/pulse_osc.h"
#include "bekkr/phase_distortion.h"
#include "bekkr/fm_voice.h"
#include "bekkr/additive.h"
#include "bekkr/formant_osc.h"
#include "bekkr/noise.h"
#include "bekkr/plucked_string.h"
#include "bekkr/bowed_string.h"
#include "bekkr/blown_pipe.h"

#define SR 48000.0f
#define LEN 48000
static float g_buf[LEN];

static int rising_zero_crossings(const float *x, int n) {
    int count = 0;
    for (int i = 1; i < n; i++)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) count++;
    return count;
}

static double rms(const float *x, int n) {
    double acc = 0.0;
    for (int i = 0; i < n; i++) acc += (double)x[i] * x[i];
    return sqrt(acc / (n > 0 ? n : 1));
}

static double peak(const float *x, int n) {
    double p = 0.0;
    for (int i = 0; i < n; i++) p = fmax(p, fabs(x[i]));
    return p;
}

static double mean(const float *x, int n) {
    double acc = 0.0;
    for (int i = 0; i < n; i++) acc += x[i];
    return acc / n;
}

/* Lag in [lo, hi] maximising the normalised autocorrelation. */
static int best_lag(const float *x, int n, int lo, int hi) {
    int best = lo;
    double best_r = -2.0;
    for (int lag = lo; lag <= hi; lag++) {
        double xy = 0.0, xx = 0.0, yy = 0.0;
        for (int i = 0; i + lag < n; i++) {
            xy += (double)x[i] * x[i + lag];
            xx += (double)x[i] * x[i];
            yy += (double)x[i + lag] * x[i + lag];
        }
        double r = xy / sqrt(xx * yy + 1e-30);
        if (r > best_r) { best_r = r; best = lag; }
    }
    return best;
}

/* Max |x[i] − x[i + lag]|: 0 for a signal periodic in `lag`. */
static double periodic_error(const float *x, int n, int lag) {
    double e = 0.0;
    for (int i = 0; i + lag < n; i++) e = fmax(e, fabs(x[i] - x[i + lag]));
    return e;
}

/* Power at `hz` (Goertzel). */
static double tone_power(const float *x, int n, double hz, double sr) {
    double w = 2.0 * 3.14159265358979 * hz / sr, c = 2.0 * cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; i++) {
        double s0 = x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return (s1 * s1 + s2 * s2 - c * s1 * s2) / ((double)n * n);
}

/* ── Per-unit checks ──────────────────────────────────────────────── */

static void test_supersaw(void) {
    bk_supersaw s;
    CHECK(bk_supersaw_init(&s, SR) == BK_OK, "supersaw init");
    /* Mix 0 is a single saw at the note. */
    bk_supersaw_set_param(&s, BK_SUPERSAW_MIX, 0.0f);
    bk_supersaw_note_on(&s, 1000.0f, 1.0f);
    bk_supersaw_reset(&s);
    bk_supersaw_process(&s, g_buf, LEN);
    int zc = rising_zero_crossings(g_buf, LEN);
    CHECK(abs(zc - 1000) <= 1, "supersaw centre pitch: %d cycles, want 1000", zc);
    CHECK(fabs(peak(g_buf, LEN) - 0.25) < 0.02, "supersaw single saw peak %g", peak(g_buf, LEN));

    /* Full mix without detune stays periodic; detune breaks that. */
    bk_supersaw_set_param(&s, BK_SUPERSAW_MIX, 1.0f);
    bk_supersaw_set_param(&s, BK_SUPERSAW_DETUNE, 0.0f);
    bk_supersaw_note_on(&s, 480.0f, 1.0f);   /* period 100 samples */
    bk_supersaw_reset(&s);
    bk_supersaw_process(&s, g_buf, 4800);
    double e0 = periodic_error(g_buf + 200, 4000, 100);
    bk_supersaw_set_param(&s, BK_SUPERSAW_DETUNE, 75.0f);
    bk_supersaw_reset(&s);
    bk_supersaw_process(&s, g_buf, 4800);
    double e1 = periodic_error(g_buf + 200, 4000, 100);
    CHECK(e0 < 0.01 && e1 > 0.1, "supersaw detune spread: %g vs %g", e0, e1);
    double p = peak(g_buf, 4800);
    CHECK(p > 0.5 && p < 1.5, "supersaw full stack peak %g", p);
}

static void test_sub_osc(void) {
    bk_sub_osc s;
    CHECK(bk_sub_osc_init(&s, SR) == BK_OK, "sub init");
    bk_sub_osc_process(&s, g_buf, 4800);
    CHECK(peak(g_buf, 4800) == 0.0, "sub silent before a note");

    /* Note at 880 Hz sounds an octave down. */
    bk_sub_osc_note_on(&s, 880.0f, 1.0f);
    bk_sub_osc_process(&s, g_buf, LEN);
    int zc = rising_zero_crossings(g_buf + 4800, LEN - 4800);
    CHECK(abs(zc - 396) <= 2, "sub pitch: %d cycles in 0.9 s, want 396 (440 Hz)", zc);
    double p = peak(g_buf + 24000, 24000);
    CHECK(fabs(p - 0.8) < 0.02, "sub level: peak %g, want 0.8", p);

    /* Release: about 50 ms time constant. */
    bk_sub_osc_note_off(&s);
    bk_sub_osc_process(&s, g_buf, 24000);
    CHECK(peak(g_buf + 9600, 2400) < 0.8 * 0.05, "sub released: %g", peak(g_buf + 9600, 2400));
    CHECK(peak(g_buf, 480) > 0.4, "sub release is soft, not a cut");

    /* Octave 0 plays in unison. */
    bk_sub_osc_set_param(&s, BK_SUB_OSC_OCTAVE, 0.0f);
    bk_sub_osc_note_on(&s, 880.0f, 1.0f);
    bk_sub_osc_process(&s, g_buf, LEN);
    zc = rising_zero_crossings(g_buf + 4800, LEN - 4800);
    CHECK(abs(zc - 792) <= 2, "sub octave 0: %d cycles", zc);
}

static void test_pulse_osc(void) {
    bk_pulse_osc o;
    CHECK(bk_pulse_osc_init(&o, SR) == BK_OK, "pulse init");
    bk_pulse_osc_note_on(&o, 100.0f, 1.0f);
    bk_pulse_osc_reset(&o);
    bk_pulse_osc_set_param(&o, BK_PULSE_OSC_WIDTH, 0.25f);
    bk_pulse_osc_process(&o, g_buf, LEN);
    double m = mean(g_buf, LEN);
    CHECK(fabs(m - (-0.5)) < 0.01, "pulse width .25 mean %g, want -0.5", m);
    int zc = rising_zero_crossings(g_buf, LEN);
    CHECK(abs(zc - 100) <= 1, "pulse pitch: %d", zc);
    bk_pulse_osc_set_param(&o, BK_PULSE_OSC_WIDTH, 0.5f);
    bk_pulse_osc_process(&o, g_buf, LEN);
    CHECK(fabs(mean(g_buf, LEN)) < 0.01, "pulse square mean %g", mean(g_buf, LEN));
    CHECK(peak(g_buf, LEN) < 1.3, "pulse peak %g", peak(g_buf, LEN));
}

static void test_phase_distortion(void) {
    bk_phase_distortion o;
    CHECK(bk_phase_distortion_init(&o, SR) == BK_OK, "pd init");
    bk_phase_distortion_note_on(&o, 300.0f, 1.0f);
    bk_phase_distortion_reset(&o);
    /* Amount 0 is a pure sine. */
    bk_phase_distortion_set_param(&o, BK_PHASE_DISTORTION_AMOUNT, 0.0f);
    bk_phase_distortion_process(&o, g_buf, 4800);
    double err = 0.0;
    for (int i = 0; i < 4800; i++)
        err = fmax(err, fabs(g_buf[i] - sin(2.0 * 3.14159265358979 * 300.0 * i / SR)));
    CHECK(err < 1e-3, "pd amount 0 is a sine (err %g)", err);

    /* Higher amounts add harmonics: 2nd-harmonic power appears. */
    double h2[2];
    for (int k = 0; k < 2; k++) {
        bk_phase_distortion_set_param(&o, BK_PHASE_DISTORTION_AMOUNT, k ? 1.0f : 0.0f);
        bk_phase_distortion_reset(&o);
        bk_phase_distortion_process(&o, g_buf, 4800);
        h2[k] = tone_power(g_buf, 4800, 600.0, SR);
    }
    CHECK(h2[1] > 1e-3 && h2[0] < 1e-8, "pd amount brightens: %g vs %g", h2[1], h2[0]);
    int zc = rising_zero_crossings(g_buf, 4800);
    CHECK(abs(zc - 30) <= 1, "pd pitch: %d", zc);
}

static void test_fm_voice(void) {
    bk_fm_voice v;
    CHECK(bk_fm_voice_init(&v, SR) == BK_OK, "fm init");
    bk_fm_voice_process(&v, g_buf, 480);
    CHECK(peak(g_buf, 480) == 0.0, "fm silent before a note");

    /* Index 0: a sine at the note, starting at the velocity, decaying
     * with the amp time constant. */
    bk_fm_voice_set_param(&v, BK_FM_VOICE_INDEX, 0.0f);
    bk_fm_voice_set_param(&v, BK_FM_VOICE_DECAY, 0.5f);
    bk_fm_voice_note_on(&v, 1000.0f, 0.5f);
    bk_fm_voice_process(&v, g_buf, LEN);
    int zc = rising_zero_crossings(g_buf, 24000);
    CHECK(abs(zc - 500) <= 1, "fm pitch: %d", zc);
    CHECK(fabs(peak(g_buf, 48) - 0.5) < 0.01, "fm velocity: %g", peak(g_buf, 48));
    double at_tau = peak(g_buf + 24000 - 48, 96);
    CHECK(fabs(at_tau - 0.5 * exp(-1.0)) < 0.01, "fm decay at tau: %g", at_tau);

    /* With index the attack is bright and the modulator fades. */
    bk_fm_voice_set_param(&v, BK_FM_VOICE_INDEX, 5.0f);
    bk_fm_voice_set_param(&v, BK_FM_VOICE_RATIO, BK_FM_VOICE_RATIO_1);
    bk_fm_voice_set_param(&v, BK_FM_VOICE_DECAY, 3.0f);
    bk_fm_voice_set_param(&v, BK_FM_VOICE_MOD_DECAY, 0.05f);
    bk_fm_voice_note_on(&v, 500.0f, 1.0f);
    bk_fm_voice_process(&v, g_buf, LEN);
    double early = tone_power(g_buf, 960, 2000.0, SR) / tone_power(g_buf, 960, 500.0, SR);
    double late = tone_power(g_buf + 38400, 960, 2000.0, SR) / tone_power(g_buf + 38400, 960, 500.0, SR);
    CHECK(early > 100.0 * late, "fm tine: harmonic ratio early %g late %g", early, late);
}

static void test_additive(void) {
    bk_additive a;
    CHECK(bk_additive_init(&a, SR) == BK_OK, "additive init");
    bk_additive_note_on(&a, 200.0f, 1.0f);
    /* One harmonic is a unit sine. */
    bk_additive_set_param(&a, BK_ADDITIVE_COUNT, 1.0f);
    bk_additive_process(&a, g_buf, 4800);
    CHECK(fabs(peak(g_buf, 4800) - 1.0) < 1e-3, "additive count 1 peak %g", peak(g_buf, 4800));
    /* Odd-only spectrum: half-wave antisymmetric. */
    bk_additive_set_param(&a, BK_ADDITIVE_COUNT, 16.0f);
    bk_additive_set_param(&a, BK_ADDITIVE_EVENNESS, 0.0f);
    bk_additive_reset(&a);
    bk_additive_process(&a, g_buf, 4800);
    double e = 0.0;
    for (int i = 0; i + 120 < 4800; i++) e = fmax(e, fabs(g_buf[i] + g_buf[i + 120]));
    CHECK(e < 1e-4, "additive odd-only antisymmetry %g", e);
    double h2 = tone_power(g_buf, 4800, 400.0, SR), h3 = tone_power(g_buf, 4800, 600.0, SR);
    CHECK(h2 < 1e-6 * h3, "additive evenness 0 removes 2nd harmonic");
    /* Tilt: steeper slope → less 3rd harmonic. */
    bk_additive_set_param(&a, BK_ADDITIVE_TILT, -18.0f);
    bk_additive_process(&a, g_buf, 4800);
    double h3_steep = tone_power(g_buf, 4800, 600.0, SR);
    CHECK(h3_steep < 0.1 * h3, "additive tilt: %g vs %g", h3_steep, h3);
    /* Harmonics above Nyquist are dropped: high note stays clean. */
    bk_additive_set_param(&a, BK_ADDITIVE_TILT, 0.0f);
    bk_additive_set_param(&a, BK_ADDITIVE_EVENNESS, 1.0f);
    bk_additive_note_on(&a, 15000.0f, 1.0f);
    bk_additive_process(&a, g_buf, 4800);
    CHECK(peak(g_buf, 4800) <= 1.0001, "additive high note peak %g", peak(g_buf, 4800));
}

static void test_formant_osc(void) {
    bk_formant_osc f;
    CHECK(bk_formant_osc_init(&f, SR) == BK_OK, "formant init");
    bk_formant_osc_note_on(&f, 110.0f, 1.0f);
    /* "ee" has F2 near 2290 Hz, "ah" near 1220 Hz: compare harmonics
     * 21 (2310 Hz) and 11 (1210 Hz). */
    double ratio[2];
    int vowels[2] = { BK_FORMANT_OSC_AH, BK_FORMANT_OSC_EE };
    for (int k = 0; k < 2; k++) {
        bk_formant_osc_set_param(&f, BK_FORMANT_OSC_VOWEL, (float)vowels[k]);
        bk_formant_osc_reset(&f);
        bk_formant_osc_process(&f, g_buf, LEN);
        ratio[k] = tone_power(g_buf + 4800, 43200, 2310.0, SR)
                 / tone_power(g_buf + 4800, 43200, 1210.0, SR);
    }
    CHECK(ratio[1] > 30.0 * ratio[0], "formant vowels: ee %g vs ah %g", ratio[1], ratio[0]);
    int lag = best_lag(g_buf + 4800, 9600, 300, 600);
    CHECK(abs(lag - 436) <= 2, "formant pitch: lag %d, want 436", lag);
    double p = peak(g_buf, LEN);
    CHECK(p > 0.05 && p < 1.0, "formant level %g", p);
}

static void test_noise(void) {
    bk_noise n;
    CHECK(bk_noise_init(&n, SR) == BK_OK, "noise init");
    double r1[3];
    for (int c = 0; c < 3; c++) {
        bk_noise_set_param(&n, BK_NOISE_COLOR, (float)c);
        bk_noise_set_param(&n, BK_NOISE_LEVEL, 1.0f);
        bk_noise_reset(&n);
        bk_noise_process(&n, g_buf, LEN);
        double xy = 0.0, xx = 0.0;
        for (int i = 1; i < LEN; i++) { xy += g_buf[i] * g_buf[i - 1]; xx += g_buf[i] * g_buf[i]; }
        r1[c] = xy / xx;
        if (c != BK_NOISE_BROWN)
            CHECK(fabs(mean(g_buf, LEN)) < 0.1 * rms(g_buf, LEN), "noise %d mean", c);
        if (c == 0) {
            double want = 0.3 / sqrt(3.0);
            CHECK(fabs(rms(g_buf, LEN) - want) < 0.01, "white rms %g, want %g", rms(g_buf, LEN), want);
            CHECK(peak(g_buf, LEN) <= 0.3001, "white peak %g", peak(g_buf, LEN));
        }
    }
    CHECK(fabs(r1[0]) < 0.02 && r1[1] > 0.3 && r1[2] > r1[1], "noise colors: lag-1 r %g %g %g",
          r1[0], r1[1], r1[2]);
    /* Reset reseeds: identical output. */
    bk_noise_reset(&n);
    float a = bk_noise_tick(&n);
    bk_noise_reset(&n);
    CHECK(bk_noise_tick(&n) == a, "noise reproducible after reset");
    /* Pink keeps its loudness at other rates. */
    bk_noise n2;
    bk_noise_init(&n2, 96000.0f);
    bk_noise_set_param(&n2, BK_NOISE_LEVEL, 1.0f);
    bk_noise_set_param(&n, BK_NOISE_COLOR, BK_NOISE_PINK);
    bk_noise_reset(&n);
    bk_noise_process(&n, g_buf, LEN);
    double r48 = rms(g_buf, LEN);
    bk_noise_process(&n2, g_buf, LEN);
    double r96 = rms(g_buf, LEN);
    CHECK(fabs(r96 / r48 - 1.0) < 0.25, "pink rms 48k %g vs 96k %g", r48, r96);
}

static void *voice_mem(size_t (*size_fn)(float), float sr, size_t *size) {
    *size = size_fn(sr);
    return malloc(*size);
}

static void test_plucked_string(void) {
    size_t size;
    void *mem = voice_mem(bk_plucked_string_memory_size, SR, &size);
    bk_plucked_string s;
    CHECK(bk_plucked_string_init(&s, SR, NULL, size) == BK_ERR_ARGUMENT, "pluck NULL memory");
    CHECK(bk_plucked_string_init(&s, SR, mem, size - 1) == BK_ERR_MEMORY_SIZE, "pluck small memory");
    CHECK(bk_plucked_string_init(&s, SR, mem, size) == BK_OK, "pluck init");
    bk_plucked_string_process(&s, g_buf, 480);
    CHECK(peak(g_buf, 480) == 0.0, "pluck silent before a note");

    /* Pitch: 220 Hz → period 218.2 samples (tuned by the allpass). */
    bk_plucked_string_note_on(&s, 220.0f, 1.0f);
    bk_plucked_string_process(&s, g_buf, LEN);
    int lag = best_lag(g_buf + 4800, 9600, 150, 300);
    CHECK(abs(lag - 218) <= 1, "pluck pitch: lag %d, want 218", lag);
    double early = rms(g_buf, 4800), late = rms(g_buf + 38400, 4800);
    CHECK(late < 0.5 * early && late > 0.0, "pluck decays: %g -> %g", early, late);
    CHECK(peak(g_buf, LEN) <= 0.8001, "pluck peak within excitation %g", peak(g_buf, LEN));

    /* Velocity scales the pluck; longer decay rings longer. */
    bk_plucked_string_note_on(&s, 220.0f, 0.5f);
    bk_plucked_string_process(&s, g_buf, 4800);
    CHECK(peak(g_buf, 4800) <= 0.4001, "pluck velocity %g", peak(g_buf, 4800));
    double tail[2];
    for (int k = 0; k < 2; k++) {
        bk_plucked_string_set_param(&s, BK_PLUCKED_STRING_DECAY, k ? 1.0f : 0.2f);
        bk_plucked_string_reset(&s);
        bk_plucked_string_note_on(&s, 220.0f, 1.0f);
        bk_plucked_string_process(&s, g_buf, LEN);
        tail[k] = rms(g_buf + 24000, 24000);
    }
    CHECK(tail[1] > 10.0 * tail[0], "pluck decay param: %g vs %g", tail[1], tail[0]);
    free(mem);
}

static void test_bowed_string(void) {
    size_t size;
    void *mem = voice_mem(bk_bowed_string_memory_size, SR, &size);
    bk_bowed_string s;
    CHECK(bk_bowed_string_init(&s, SR, mem, size) == BK_OK, "bow init");
    bk_bowed_string_note_on(&s, 220.0f, 1.0f);
    bk_bowed_string_process(&s, g_buf, LEN);
    /* Sustains while held. */
    double held = rms(g_buf + 38400, 9600);
    CHECK(held > 0.05, "bow sustains: %g", held);
    int lag = best_lag(g_buf + 24000, 9600, 150, 300);
    CHECK(abs(lag - 218) <= 2, "bow pitch: lag %d, want 218", lag);
    /* Rings out after note_off (damped, so it is quick to test). */
    bk_bowed_string_set_param(&s, BK_BOWED_STRING_DAMPING, 0.8f);
    bk_bowed_string_note_off(&s);
    for (int k = 0; k < 3; k++) bk_bowed_string_process(&s, g_buf, LEN);
    double after = rms(g_buf + 38400, 9600);
    CHECK(after < 0.5 * held, "bow rings out: %g -> %g", held, after);
    /* Bend +12 st halves the period. */
    bk_bowed_string_set_param(&s, BK_BOWED_STRING_DAMPING, 0.3f);
    bk_bowed_string_set_param(&s, BK_BOWED_STRING_BEND, 12.0f);
    bk_bowed_string_note_on(&s, 220.0f, 1.0f);
    bk_bowed_string_process(&s, g_buf, LEN);
    lag = best_lag(g_buf + 24000, 9600, 80, 150);
    CHECK(abs(lag - 109) <= 2, "bow bend: lag %d, want 109", lag);
    free(mem);
}

static void test_blown_pipe(void) {
    size_t size;
    void *mem = voice_mem(bk_blown_pipe_memory_size, SR, &size);
    bk_blown_pipe p;
    CHECK(bk_blown_pipe_init(&p, SR, mem, size) == BK_OK, "blown init");
    bk_blown_pipe_note_on(&p, 220.0f, 1.0f);
    bk_blown_pipe_process(&p, g_buf, 9600);
    double held = rms(g_buf + 4800, 4800);
    CHECK(held > 0.01, "blown sounds while held: %g", held);
    int lag = best_lag(g_buf + 4800, 4800, 150, 300);
    CHECK(abs(lag - 218) <= 3, "blown pitch: lag %d, want 218", lag);
    /* No breath, no sound: breath 0 stays silent... */
    bk_blown_pipe_set_param(&p, BK_BLOWN_PIPE_BREATH, 0.0f);
    bk_blown_pipe_note_on(&p, 220.0f, 1.0f);
    bk_blown_pipe_process(&p, g_buf, 4800);
    CHECK(peak(g_buf, 4800) == 0.0, "blown breath 0 is silent");
    /* ...and note_off stops the breath: the tube rings down. */
    bk_blown_pipe_set_param(&p, BK_BLOWN_PIPE_BREATH, 0.6f);
    bk_blown_pipe_set_param(&p, BK_BLOWN_PIPE_DAMPING, 0.8f);
    bk_blown_pipe_note_on(&p, 220.0f, 1.0f);
    bk_blown_pipe_process(&p, g_buf, 9600);
    bk_blown_pipe_note_off(&p);
    bk_blown_pipe_process(&p, g_buf, LEN);
    double start = rms(g_buf, 960);
    for (int k = 0; k < 2; k++) bk_blown_pipe_process(&p, g_buf, LEN);
    double tail = rms(g_buf + 38400, 9600);
    CHECK(tail < 0.5 * start, "blown rings down after note_off: %g -> %g", start, tail);
    free(mem);
}

void test_voices(void) {
    const bk_unit_class *classes[] = {
        &bk_supersaw_class, &bk_sub_osc_class, &bk_pulse_osc_class,
        &bk_phase_distortion_class, &bk_fm_voice_class, &bk_additive_class,
        &bk_formant_osc_class, &bk_noise_class, &bk_plucked_string_class,
        &bk_bowed_string_class, &bk_blown_pipe_class,
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++)
        bk_test_unit_class(classes[i]);

    test_supersaw();
    test_sub_osc();
    test_pulse_osc();
    test_phase_distortion();
    test_fm_voice();
    test_additive();
    test_formant_osc();
    test_noise();
    test_plucked_string();
    test_bowed_string();
    test_blown_pipe();
}
