/*
 * Voice batch tests: generic contract plus behavioural checks for the
 * oscillators, FM voice, noise and the physical models.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/saw_stack.h"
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

static void test_saw_stack(void) {
    bk_saw_stack s;
    CHECK(bk_saw_stack_init(&s, SR) == BK_OK, "saw_stack init");
    /* Mix 0 is a single saw at the note. */
    bk_saw_stack_set_param(&s, BK_SAW_STACK_MIX, 0.0f);
    bk_saw_stack_note_on(&s, 1000.0f, 1.0f);
    bk_saw_stack_reset(&s);
    bk_saw_stack_process(&s, g_buf, LEN);
    int zc = rising_zero_crossings(g_buf, LEN);
    CHECK(abs(zc - 1000) <= 1, "saw_stack centre pitch: %d cycles, want 1000", zc);
    CHECK(fabs(peak(g_buf, LEN) - 0.25) < 0.02, "saw_stack single saw peak %g", peak(g_buf, LEN));

    /* Full mix without detune stays periodic; detune breaks that. */
    bk_saw_stack_set_param(&s, BK_SAW_STACK_MIX, 1.0f);
    bk_saw_stack_set_param(&s, BK_SAW_STACK_DETUNE, 0.0f);
    bk_saw_stack_note_on(&s, 480.0f, 1.0f);   /* period 100 samples */
    bk_saw_stack_reset(&s);
    bk_saw_stack_process(&s, g_buf, 4800);
    double e0 = periodic_error(g_buf + 200, 4000, 100);
    bk_saw_stack_set_param(&s, BK_SAW_STACK_DETUNE, 75.0f);
    bk_saw_stack_reset(&s);
    bk_saw_stack_process(&s, g_buf, 4800);
    double e1 = periodic_error(g_buf + 200, 4000, 100);
    CHECK(e0 < 0.01 && e1 > 0.1, "saw_stack detune spread: %g vs %g", e0, e1);
    double p = peak(g_buf, 4800);
    CHECK(p > 0.5 && p < 1.5, "saw_stack full stack peak %g", p);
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
        /* Pink's lowest corner (~16 Hz) lets a 1 s mean wander by about
         * a tenth of the rms; white must be centred much tighter. */
        if (c != BK_NOISE_BROWN)
            CHECK(fabs(mean(g_buf, LEN)) < (c ? 0.3 : 0.02) * rms(g_buf, LEN),
                  "noise %d mean %g, rms %g", c, mean(g_buf, LEN), rms(g_buf, LEN));
        if (c == 0) {
            double want = 1.0 / sqrt(3.0);   /* full-scale uniform */
            CHECK(fabs(rms(g_buf, LEN) - want) < 0.02, "white rms %g, want %g", rms(g_buf, LEN), want);
            CHECK(peak(g_buf, LEN) <= 1.0001, "white peak %g", peak(g_buf, LEN));
        }
    }
    CHECK(fabs(r1[0]) < 0.02 && r1[1] > 0.3 && r1[2] > r1[1], "noise colors: lag-1 r %g %g %g",
          r1[0], r1[1], r1[2]);
    /* Reset restarts the sequence; seeds select different sequences. */
    bk_noise_reset(&n);
    float a = bk_noise_tick(&n);
    bk_noise_reset(&n);
    CHECK(bk_noise_tick(&n) == a, "noise reproducible after reset");
    bk_noise_seed(&n, 77u);
    bk_noise_reset(&n);
    float b = bk_noise_tick(&n);
    CHECK(b != a, "noise seed changes the sequence");
    bk_noise_tick(&n);
    bk_noise_reset(&n);
    CHECK(bk_noise_tick(&n) == b, "noise reset restarts from the seed");
    bk_noise_seed(&n, 0u);
    bk_noise_reset(&n);
    CHECK(bk_noise_tick(&n) == a, "noise seed 0 is the default seed");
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

    /* Seeds give different plucks; reset replays the seeded one. */
    float first[2];
    for (int k = 0; k < 2; k++) {
        bk_plucked_string_seed(&s, k ? 99u : 0u);
        bk_plucked_string_note_on(&s, 220.0f, 1.0f);
        first[k] = 0.0f;
        for (int i = 0; i < 64; i++) first[k] += bk_plucked_string_tick(&s);
    }
    CHECK(first[0] != first[1], "pluck seed changes the excitation");
    bk_plucked_string_reset(&s);
    bk_plucked_string_note_on(&s, 220.0f, 1.0f);
    float again = 0.0f;
    for (int i = 0; i < 64; i++) again += bk_plucked_string_tick(&s);
    CHECK(again == first[1], "pluck reset restarts from the seed");
    free(mem);
}

/* ── Sustained physical models: held-note behaviour ───────────────────
 *
 * Every pitch × param corner: an 8 s held note must stay finite, within
 * ±1.2, free of DC drift, still sounding at 4 s, at the played pitch
 * (not an octave up), and fall silent within 0.75 s of note_off. */

#define HELD_S    8.0
#define RELEASE_S 1.5

/* Normalised autocorrelation at a fractional lag. */
static double corr_at(const float *x, int n, double lag) {
    int l = (int)lag;
    double f = lag - l, xy = 0.0, xx = 0.0, yy = 0.0;
    for (int i = 0; i + l + 1 < n; i++) {
        double y = x[i + l] * (1.0 - f) + x[i + l + 1] * f;
        xy += x[i] * y;
        xx += (double)x[i] * x[i];
        yy += y * y;
    }
    return xy / sqrt(xx * yy + 1e-30);
}

/* Period in samples near `expect` (±25 %), refined by a parabola. */
static double measure_period(const float *x, int n, double expect) {
    int lo = (int)(expect * 0.8), hi = (int)(expect * 1.25) + 1;
    if (lo < 2) lo = 2;
    int best = lo;
    double r_best = -2.0;
    for (int lag = lo; lag <= hi; lag++) {
        double r = corr_at(x, n, lag);
        if (r > r_best) { r_best = r; best = lag; }
    }
    double a = corr_at(x, n, best - 1), b = r_best, c = corr_at(x, n, best + 1);
    double d = a - 2.0 * b + c;
    return d < 0.0 ? best + 0.5 * (a - c) / d : best;
}

static void check_held_note(const bk_unit_class *cls, float sr, float hz, float vel,
                            const float *params, int np) {
    void *u = bk_unit_new(cls, sr);
    for (int i = 0; i < np; i++) cls->set_param(u, i, params[i]);
    int held = (int)(HELD_S * sr), rel = (int)(RELEASE_S * sr);
    float *g_long = (float *)malloc((size_t)(held + rel) * sizeof(float));
    float *out[1] = { g_long };
    cls->note_on(u, hz, vel);
    cls->process(u, NULL, out, held);
    cls->note_off(u, hz);
    out[0] = g_long + held;
    cls->process(u, NULL, out, rel);

    char what[96];
    snprintf(what, sizeof what, "%s %.0f Hz @%.0f p=%.2g,%.2g,%.2g", cls->id, hz, sr,
             params[0], params[1], params[2]);
    int finite = 1;
    for (int i = 0; i < held + rel; i++) if (!isfinite(g_long[i])) finite = 0;
    CHECK(finite, "%s: not finite", what);
    if (!finite) { free(g_long); bk_unit_free(u); return; }
    double pk = peak(g_long, held);
    CHECK(pk <= 1.2, "%s: peak %g", what, pk);
    double m = mean(g_long + (int)(0.5 * sr), held - (int)(0.5 * sr));
    CHECK(fabs(m) < 0.01, "%s: mean %g", what, m);
    const float *at4 = g_long + (int)(3.5 * sr);
    double level = rms(at4, (int)sr);
    CHECK(level > 0.03, "%s: silent at 4 s (rms %g)", what, level);
    int win = (int)(0.1 * sr);
    double period = sr / hz;
    double got = measure_period(at4, win, period);
    double cents = 1200.0 * log2(period / got);
    CHECK(fabs(cents) < 20.0, "%s: pitch off by %.0f cents", what, cents);
    double octave = corr_at(at4, win, 0.5 * period);
    CHECK(octave < 0.8, "%s: sounds an octave up (r %g)", what, octave);
    double after = peak(g_long + held + (int)(0.75 * sr), rel - (int)(0.75 * sr));
    CHECK(after < 1e-3, "%s: still sounding after note_off (%g)", what, after);
    free(g_long);
    bk_unit_free(u);
}

/* Default, then every min/max corner of the first three params (with
 * `lo0` in place of param 0's minimum where 0 means "silent"). */
static void check_held_corners(const bk_unit_class *cls, float sr, float lo0) {
    static const float pitches[] = { 41.2f, 110.0f, 440.0f, 1000.0f, 2000.0f };
    float p[4];
    for (int k = 0; k < 5; k++) {
        for (int c = -1; c < 8; c++) {
            for (int i = 0; i < cls->num_params; i++) p[i] = cls->params[i].def;
            if (c >= 0)
                for (int i = 0; i < 3; i++)
                    p[i] = (c >> i) & 1 ? cls->params[i].max
                                        : (i == 0 ? lo0 : cls->params[i].min);
            check_held_note(cls, sr, pitches[k], 1.0f, p, cls->num_params);
        }
    }
}

/* Power of the k-th harmonic over the fundamental, in dB. The pitch is
 * measured first (near `hz`) so the bins land on the partials. */
static double harmonic_db(const float *x, int n, double hz, int k, double sr) {
    double f0 = sr / measure_period(x, 4800, sr / hz);
    return 10.0 * log10(tone_power(x, n, f0 * k, sr) / tone_power(x, n, f0, sr) + 1e-20);
}

/* Render a held note at 220 Hz (period ≈ 218.2 samples) after 2 s. */
static void render_220(const bk_unit_class *cls, void *u, float vel) {
    float *out[1] = { g_buf };
    cls->reset(u);
    cls->note_on(u, 220.0f, vel);
    for (int k = 0; k < 2; k++) cls->process(u, NULL, out, LEN);
}

static void test_bowed_string(void) {
    size_t size;
    void *mem = voice_mem(bk_bowed_string_memory_size, SR, &size);
    bk_bowed_string s;
    CHECK(bk_bowed_string_init(&s, SR, NULL, size) == BK_ERR_ARGUMENT, "bow NULL memory");
    CHECK(bk_bowed_string_init(&s, SR, mem, size - 1) == BK_ERR_MEMORY_SIZE, "bow small memory");
    CHECK(bk_bowed_string_init(&s, SR, mem, size) == BK_OK, "bow init");
    bk_bowed_string_process(&s, g_buf, 480);
    CHECK(peak(g_buf, 480) == 0.0, "bow silent before a note");

    check_held_corners(&bk_bowed_string_class, SR, 0.0f);
    check_held_corners(&bk_bowed_string_class, 44100.0f, 0.0f);
    /* A few spot checks at the extreme rates. */
    float def[4] = { 0.5f, 0.3f, 0.3f, 0.0f };
    check_held_note(&bk_bowed_string_class, 22050.0f, 1000.0f, 1.0f, def, 4);
    check_held_note(&bk_bowed_string_class, 96000.0f, 41.2f, 1.0f, def, 4);
    check_held_note(&bk_bowed_string_class, 96000.0f, 2000.0f, 1.0f, def, 4);

    const bk_unit_class *cls = &bk_bowed_string_class;
    void *u = bk_unit_new(cls, SR);
    /* Velocity is bow speed: level scales, tone does not. */
    render_220(cls, u, 1.0f);
    double loud = rms(g_buf, LEN), h3_loud = harmonic_db(g_buf, LEN, 220.0, 3, SR);
    render_220(cls, u, 0.5f);
    double soft = rms(g_buf, LEN), h3_soft = harmonic_db(g_buf, LEN, 220.0, 3, SR);
    CHECK(fabs(soft / loud - 0.5) < 0.1, "bow velocity scales level: %g vs %g", soft, loud);
    CHECK(fabs(h3_soft - h3_loud) < 3.0, "bow velocity keeps the tone: %g vs %g dB",
          h3_soft, h3_loud);
    /* Position: at the bridge a bright, saw-like spectrum; mid-string
     * the even harmonics drop out. */
    double h2[2];
    for (int k = 0; k < 2; k++) {
        cls->set_param(u, BK_BOWED_STRING_POSITION, k ? 1.0f : 0.0f);
        render_220(cls, u, 1.0f);
        h2[k] = harmonic_db(g_buf, LEN, 220.0, 2, SR);
    }
    CHECK(h2[0] > -12.0 && h2[1] < h2[0] - 12.0, "bow position: h2 %g dB vs %g dB", h2[0], h2[1]);
    cls->set_param(u, BK_BOWED_STRING_POSITION, 0.3f);
    /* Pressure brings out the upper partials. */
    double h5[2];
    for (int k = 0; k < 2; k++) {
        cls->set_param(u, BK_BOWED_STRING_PRESSURE, k ? 1.0f : 0.0f);
        render_220(cls, u, 1.0f);
        h5[k] = harmonic_db(g_buf, LEN, 220.0, 5, SR);
    }
    CHECK(h5[1] > h5[0] + 6.0, "bow pressure brightens: h5 %g vs %g dB", h5[1], h5[0]);
    cls->set_param(u, BK_BOWED_STRING_PRESSURE, 0.5f);
    /* Damping darkens. */
    double h4[2];
    for (int k = 0; k < 2; k++) {
        cls->set_param(u, BK_BOWED_STRING_DAMPING, k ? 1.0f : 0.0f);
        render_220(cls, u, 1.0f);
        h4[k] = harmonic_db(g_buf, LEN, 220.0, 4, SR);
    }
    CHECK(h4[1] < h4[0] - 3.0, "bow damping darkens: h4 %g vs %g dB", h4[1], h4[0]);
    cls->set_param(u, BK_BOWED_STRING_DAMPING, 0.3f);
    /* Bend +12 st halves the period. */
    cls->set_param(u, BK_BOWED_STRING_BEND, 12.0f);
    render_220(cls, u, 1.0f);
    double per = measure_period(g_buf, 4800, 109.1);
    CHECK(fabs(per - 109.1) < 1.0, "bow bend: period %g, want 109.1", per);
    cls->set_param(u, BK_BOWED_STRING_BEND, 0.0f);
    /* Legato: a new note while bowing glides straight to the new pitch. */
    render_220(cls, u, 1.0f);
    cls->note_on(u, 330.0f, 1.0f);
    float *out[1] = { g_buf };
    cls->process(u, NULL, out, LEN);
    per = measure_period(g_buf + 24000, 4800, SR / 330.0);
    CHECK(fabs(per - SR / 330.0) < 1.0, "bow legato pitch: period %g", per);
    CHECK(rms(g_buf, 4800) > 0.05, "bow legato keeps sounding");
    bk_unit_free(u);
    free(mem);
}

static void test_blown_pipe(void) {
    size_t size;
    void *mem = voice_mem(bk_blown_pipe_memory_size, SR, &size);
    bk_blown_pipe p;
    CHECK(bk_blown_pipe_init(&p, SR, NULL, size) == BK_ERR_ARGUMENT, "blown NULL memory");
    CHECK(bk_blown_pipe_init(&p, SR, mem, size - 1) == BK_ERR_MEMORY_SIZE, "blown small memory");
    CHECK(bk_blown_pipe_init(&p, SR, mem, size) == BK_OK, "blown init");
    bk_blown_pipe_process(&p, g_buf, 480);
    CHECK(peak(g_buf, 480) == 0.0, "blown silent before a note");

    /* Breath 0 is silent; the corners use the softest audible breath. */
    check_held_corners(&bk_blown_pipe_class, SR, 0.15f);
    check_held_corners(&bk_blown_pipe_class, 44100.0f, 0.15f);
    float def[3] = { 0.6f, 0.4f, 0.3f };
    check_held_note(&bk_blown_pipe_class, 22050.0f, 1000.0f, 1.0f, def, 3);
    check_held_note(&bk_blown_pipe_class, 96000.0f, 41.2f, 1.0f, def, 3);
    check_held_note(&bk_blown_pipe_class, 96000.0f, 2000.0f, 1.0f, def, 3);

    const bk_unit_class *cls = &bk_blown_pipe_class;
    void *u = bk_unit_new(cls, SR);
    cls->set_param(u, BK_BLOWN_PIPE_BREATH, 0.0f);
    render_220(cls, u, 1.0f);
    CHECK(peak(g_buf, LEN) == 0.0, "blown breath 0 is silent");
    /* Breath (and velocity) set the level. */
    double lvl[2];
    for (int k = 0; k < 2; k++) {
        cls->set_param(u, BK_BLOWN_PIPE_BREATH, k ? 1.0f : 0.3f);
        render_220(cls, u, 1.0f);
        lvl[k] = rms(g_buf, LEN);
    }
    CHECK(lvl[1] > 2.5 * lvl[0], "blown breath sets level: %g vs %g", lvl[1], lvl[0]);
    cls->set_param(u, BK_BLOWN_PIPE_BREATH, 0.6f);
    render_220(cls, u, 0.5f);
    double half = rms(g_buf, LEN);
    render_220(cls, u, 1.0f);
    CHECK(fabs(half / rms(g_buf, LEN) - 0.5) < 0.1, "blown velocity scales breath");
    /* Embouchure: an off-centre jet (low) gives even harmonics, a
     * centred one (high) a hollow, odd-harmonic tone. */
    double h2[2];
    for (int k = 0; k < 2; k++) {
        cls->set_param(u, BK_BLOWN_PIPE_EMBOUCHURE, k ? 1.0f : 0.0f);
        render_220(cls, u, 1.0f);
        h2[k] = harmonic_db(g_buf, LEN, 220.0, 2, SR);
    }
    CHECK(h2[0] > -30.0 && h2[1] < h2[0] - 20.0, "blown embouchure: h2 %g vs %g dB",
          h2[0], h2[1]);
    cls->set_param(u, BK_BLOWN_PIPE_EMBOUCHURE, 0.4f);
    /* Damping darkens. */
    double h3[2];
    for (int k = 0; k < 2; k++) {
        cls->set_param(u, BK_BLOWN_PIPE_DAMPING, k ? 1.0f : 0.0f);
        render_220(cls, u, 1.0f);
        h3[k] = harmonic_db(g_buf, LEN, 220.0, 3, SR);
    }
    CHECK(h3[1] < h3[0] - 3.0, "blown damping darkens: h3 %g vs %g dB", h3[1], h3[0]);
    cls->set_param(u, BK_BLOWN_PIPE_DAMPING, 0.3f);
    /* Seeds: same seed, same breath noise; different seed, different. */
    cls->seed(u, 5u);
    render_220(cls, u, 1.0f);
    float a = g_buf[LEN - 1];
    cls->seed(u, 6u);
    render_220(cls, u, 1.0f);
    CHECK(g_buf[LEN - 1] != a, "blown seed changes the breath noise");
    cls->seed(u, 5u);
    render_220(cls, u, 1.0f);
    CHECK(g_buf[LEN - 1] == a, "blown seed is repeatable");
    cls->seed(u, 0u);
    bk_unit_free(u);
    free(mem);
}

/* active: idle before any note, busy from note_on and while held, idle
 * within `max_tail` s of the release (or of the note, for voices without
 * note_off), and quiet from then on. */
static void check_voice_active(const bk_unit_class *cls, float held_s, float max_tail) {
    void *u = bk_unit_new(cls, SR);
    float *out[1] = { g_buf };
    CHECK(cls->active && !cls->active(u), "%s: idle before any note", cls->id);
    cls->note_on(u, 220.0f, 0.8f);
    CHECK(cls->active(u), "%s: active right after note_on", cls->id);
    int held = (int)(held_s * SR);
    for (int done = 0; done < held; done += LEN / 10) {
        cls->process(u, NULL, out, LEN / 10);
        CHECK(cls->active(u), "%s: active while the note sounds (%.1f s)", cls->id,
              (double)done / SR);
    }
    CHECK(peak(g_buf, LEN / 10) > 0.01, "%s: sounding while held", cls->id);
    if (cls->note_off) cls->note_off(u, 220.0f);
    int blocks = (int)(max_tail * 100.0f), idle_at = -1;
    for (int b = 0; b < blocks && idle_at < 0; b++) {
        cls->process(u, NULL, out, LEN / 100);
        if (!cls->active(u)) idle_at = b;
    }
    CHECK(idle_at >= 0, "%s: idle within %g s of the release", cls->id, max_tail);
    cls->process(u, NULL, out, LEN);
    CHECK(peak(g_buf, LEN) < 1e-4, "%s: quiet once idle (peak %g)", cls->id, peak(g_buf, LEN));
    bk_unit_free(u);
}

void test_voices(void) {
    const bk_unit_class *classes[] = {
        &bk_saw_stack_class, &bk_sub_osc_class, &bk_pulse_osc_class,
        &bk_phase_distortion_class, &bk_fm_voice_class, &bk_additive_class,
        &bk_formant_osc_class, &bk_noise_class, &bk_plucked_string_class,
        &bk_bowed_string_class, &bk_blown_pipe_class,
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++)
        bk_test_unit_class(classes[i]);

    test_saw_stack();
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
    check_voice_active(&bk_sub_osc_class, 1.0f, 1.0f);
    check_voice_active(&bk_fm_voice_class, 0.1f, 10.0f);
    check_voice_active(&bk_plucked_string_class, 0.1f, 10.0f);
    check_voice_active(&bk_bowed_string_class, 1.0f, 5.0f);
    check_voice_active(&bk_blown_pipe_class, 1.0f, 5.0f);
    /* Free-running oscillators never go idle: no active hook. */
    CHECK(!bk_saw_stack_class.active && !bk_pulse_osc_class.active &&
          !bk_additive_class.active, "continuous oscillators leave active unset");
}
