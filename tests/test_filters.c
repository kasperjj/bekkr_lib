/*
 * Behaviour tests for the filter batch: svf, parametric_eq(_stereo),
 * tilt_eq, dj_filter, formant_filter, filter_bank, vocoder, phaser,
 * comb_resonator, lowpass_gate.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/svf.h"
#include "bekkr/parametric_eq.h"
#include "bekkr/tilt_eq.h"
#include "bekkr/dj_filter.h"
#include "bekkr/formant_filter.h"
#include "bekkr/filter_bank.h"
#include "bekkr/vocoder.h"
#include "bekkr/phaser.h"
#include "bekkr/comb_resonator.h"
#include "bekkr/lowpass_gate.h"

#define SR 48000.0f
#define TWO_PI_F 6.28318530718f

/* Steady-state RMS gain of a mono tick function for a sine at `hz`. */
typedef float (*mono_tick)(void *u, float x);

static float sine_gain(void *u, mono_tick tick, float hz) {
    double acc_in = 0.0, acc_out = 0.0;
    for (int i = 0; i < 48000; i++) {
        float x = 0.25f * sinf(TWO_PI_F * hz * (float)i / SR);
        float y = tick(u, x);
        if (i >= 24000) { acc_in += (double)x * x; acc_out += (double)y * y; }
    }
    return (float)sqrt(acc_out / acc_in);
}

static float db(float g) { return 20.0f * log10f(g); }

/* ── svf ──────────────────────────────────────────────────────────── */

static float svf_tick_g(void *u, float x) { return bk_svf_tick((bk_svf *)u, x); }

static float svf_gain(int mode, float cutoff, float res, float hz) {
    bk_svf f;
    bk_svf_init(&f, SR);
    bk_svf_set_param(&f, BK_SVF_MODE, (float)mode);
    bk_svf_set_param(&f, BK_SVF_CUTOFF, cutoff);
    bk_svf_set_param(&f, BK_SVF_RESONANCE, res);
    return sine_gain(&f, svf_tick_g, hz);
}

static void test_svf(void) {
    bk_test_unit_class(&bk_svf_class);
    float lp_pass = svf_gain(BK_SVF_LOWPASS, 1000.0f, 0.0f, 100.0f);
    float lp_stop = svf_gain(BK_SVF_LOWPASS, 1000.0f, 0.0f, 10000.0f);
    CHECK(fabsf(db(lp_pass)) < 0.5f, "svf lp passband %g dB", db(lp_pass));
    CHECK(db(lp_stop) < -38.0f, "svf lp stopband %g dB (12 dB/oct)", db(lp_stop));
    float hp_stop = svf_gain(BK_SVF_HIGHPASS, 1000.0f, 0.0f, 100.0f);
    float hp_pass = svf_gain(BK_SVF_HIGHPASS, 1000.0f, 0.0f, 10000.0f);
    CHECK(db(hp_stop) < -38.0f && fabsf(db(hp_pass)) < 0.5f, "svf hp %g / %g dB",
          db(hp_stop), db(hp_pass));
    /* Q 0.5 at resonance 0: −6 dB at the cutoff for LP; Q 20 peaks +26 dB. */
    float lp_fc = svf_gain(BK_SVF_LOWPASS, 1000.0f, 0.0f, 1000.0f);
    CHECK(fabsf(db(lp_fc) + 6.02f) < 0.3f, "svf lp at fc %g dB", db(lp_fc));
    float peak = svf_gain(BK_SVF_LOWPASS, 1000.0f, 1.0f, 1000.0f);
    CHECK(fabsf(db(peak) - 26.02f) < 0.5f, "svf resonant peak %g dB", db(peak));
    float bp = svf_gain(BK_SVF_BANDPASS, 1000.0f, 1.0f, 1000.0f);
    float bp_off = svf_gain(BK_SVF_BANDPASS, 1000.0f, 1.0f, 2000.0f);
    CHECK(bp > 10.0f && bp_off < 1.0f, "svf bandpass %g / %g", bp, bp_off);
    float notch = svf_gain(BK_SVF_NOTCH, 1000.0f, 0.5f, 1000.0f);
    CHECK(notch < 0.01f, "svf notch depth %g", notch);
}

/* ── parametric_eq ────────────────────────────────────────────────── */

static float peq_tick_g(void *u, float x) { return bk_parametric_eq_tick((bk_parametric_eq *)u, x); }

static void test_parametric_eq(void) {
    bk_test_unit_class(&bk_parametric_eq_class);
    bk_test_unit_class(&bk_parametric_eq_stereo_class);

    bk_parametric_eq e;
    bk_parametric_eq_init(&e, SR);
    float flat = sine_gain(&e, peq_tick_g, 1000.0f);
    CHECK(fabsf(db(flat)) < 0.01f, "peq flat at defaults %g dB", db(flat));

    bk_parametric_eq_set_param(&e, BK_PARAMETRIC_EQ_LOW, 12.0f);
    float lo = sine_gain(&e, peq_tick_g, 20.0f);
    CHECK(fabsf(db(lo) - 12.0f) < 0.5f, "peq low shelf %g dB", db(lo));
    bk_parametric_eq_set_param(&e, BK_PARAMETRIC_EQ_LOW, 0.0f);
    bk_parametric_eq_set_param(&e, BK_PARAMETRIC_EQ_MID, -12.0f);
    bk_parametric_eq_set_param(&e, BK_PARAMETRIC_EQ_MID_FREQUENCY, 300.0f);
    float mid = sine_gain(&e, peq_tick_g, 300.0f);
    CHECK(fabsf(db(mid) + 12.0f) < 0.3f, "peq mid bell %g dB", db(mid));
    bk_parametric_eq_set_param(&e, BK_PARAMETRIC_EQ_MID, 0.0f);
    bk_parametric_eq_set_param(&e, BK_PARAMETRIC_EQ_HIGH, -12.0f);
    float hi = sine_gain(&e, peq_tick_g, 18000.0f);
    CHECK(db(hi) < -10.0f, "peq high shelf %g dB", db(hi));

    /* Stereo: same response as mono on each channel, channels independent. */
    bk_parametric_eq m;
    bk_parametric_eq_stereo s;
    bk_parametric_eq_init(&m, SR);
    bk_parametric_eq_stereo_init(&s, SR);
    for (int p = 0; p < BK_PARAMETRIC_EQ_NUM_PARAMS; p++) {
        float v = (p == BK_PARAMETRIC_EQ_MID_FREQUENCY) ? 1500.0f : 5.0f - 4.0f * (float)p;
        bk_parametric_eq_set_param(&m, p, v);
        bk_parametric_eq_stereo_set_param(&s, p, v);
    }
    float maxd = 0.0f, r_peak = 0.0f;
    for (int i = 0; i < 4800; i++) {
        float x = bk_test_noise();
        float l = x, r = 0.0f;
        bk_parametric_eq_stereo_tick(&s, &l, &r);
        maxd = fmaxf(maxd, fabsf(l - bk_parametric_eq_tick(&m, x)));
        r_peak = fmaxf(r_peak, fabsf(r));
    }
    CHECK(maxd == 0.0f && r_peak == 0.0f, "peq stereo vs mono %g, crosstalk %g", maxd, r_peak);
}

/* ── tilt_eq ──────────────────────────────────────────────────────── */

static float tilt_tick_g(void *u, float x) {
    float l = x, r = x;
    bk_tilt_eq_tick((bk_tilt_eq *)u, &l, &r);
    return l;
}

static void test_tilt_eq(void) {
    bk_test_unit_class(&bk_tilt_eq_class);
    bk_tilt_eq t;
    bk_tilt_eq_init(&t, SR);
    bk_tilt_eq_set_param(&t, BK_TILT_EQ_TILT, 12.0f);
    float lo = sine_gain(&t, tilt_tick_g, 30.0f);
    float hi = sine_gain(&t, tilt_tick_g, 15000.0f);
    CHECK(fabsf(db(lo) + 6.0f) < 0.5f && fabsf(db(hi) - 6.0f) < 0.5f,
          "tilt +12: lows %g dB, highs %g dB", db(lo), db(hi));
    bk_tilt_eq_set_param(&t, BK_TILT_EQ_TILT, -12.0f);
    hi = sine_gain(&t, tilt_tick_g, 15000.0f);
    CHECK(fabsf(db(hi) + 6.0f) < 0.5f, "tilt -12: highs %g dB", db(hi));
    bk_tilt_eq_set_param(&t, BK_TILT_EQ_MIX, 0.0f);
    hi = sine_gain(&t, tilt_tick_g, 15000.0f);
    CHECK(fabsf(db(hi)) < 0.01f, "tilt mix 0 is dry: %g dB", db(hi));
}

/* ── dj_filter ────────────────────────────────────────────────────── */

static float dj_tick_g(void *u, float x) {
    float l = x, r = -x;
    bk_dj_filter_tick((bk_dj_filter *)u, &l, &r);
    return l;
}

static void test_dj_filter(void) {
    bk_test_unit_class(&bk_dj_filter_class);
    bk_dj_filter f;
    bk_dj_filter_init(&f, SR);
    /* Centre: bit-exact bypass. */
    int exact = 1;
    for (int i = 0; i < 4800; i++) {
        float x = bk_test_noise(), l = x, r = 0.5f * x;
        bk_dj_filter_tick(&f, &l, &r);
        if (l != x || r != 0.5f * x) exact = 0;
    }
    CHECK(exact, "dj_filter centre is bypass");
    /* −0.6: lowpass near 550 Hz. */
    bk_dj_filter_set_param(&f, BK_DJ_FILTER_FILTER, -0.6f);
    float lp_lo = sine_gain(&f, dj_tick_g, 100.0f);
    float lp_hi = sine_gain(&f, dj_tick_g, 5000.0f);
    CHECK(fabsf(db(lp_lo)) < 1.0f && db(lp_hi) < -30.0f, "dj lowpass %g / %g dB",
          db(lp_lo), db(lp_hi));
    /* +0.6: highpass near 1.8 kHz. */
    bk_dj_filter_set_param(&f, BK_DJ_FILTER_FILTER, 0.6f);
    float hp_lo = sine_gain(&f, dj_tick_g, 200.0f);
    float hp_hi = sine_gain(&f, dj_tick_g, 15000.0f);
    CHECK(db(hp_lo) < -30.0f && fabsf(db(hp_hi)) < 1.0f, "dj highpass %g / %g dB",
          db(hp_lo), db(hp_hi));
    /* Resonance lifts the corner. */
    bk_dj_filter_set_param(&f, BK_DJ_FILTER_FILTER, -0.5f);  /* 1 kHz */
    float flat = sine_gain(&f, dj_tick_g, 1000.0f);
    bk_dj_filter_set_param(&f, BK_DJ_FILTER_RESONANCE, 1.0f);
    float res = sine_gain(&f, dj_tick_g, 1000.0f);
    CHECK(res > 5.0f * flat, "dj resonance %g vs %g", res, flat);
}

/* ── formant_filter ───────────────────────────────────────────────── */

static float ff_tick_g(void *u, float x) { return bk_formant_filter_tick((bk_formant_filter *)u, x); }

static void test_formant_filter(void) {
    bk_test_unit_class(&bk_formant_filter_class);
    bk_formant_filter f;
    bk_formant_filter_init(&f, SR);
    bk_formant_filter_set_param(&f, BK_FORMANT_FILTER_FORMANT1, 500.0f);
    bk_formant_filter_set_param(&f, BK_FORMANT_FILTER_FORMANT2, 2000.0f);
    float at1 = sine_gain(&f, ff_tick_g, 500.0f);
    float at2 = sine_gain(&f, ff_tick_g, 2000.0f);
    float off = sine_gain(&f, ff_tick_g, 1000.0f);
    CHECK(fabsf(at1 - 1.0f) < 0.05f && fabsf(at2 - 1.0f) < 0.05f,
          "formant peaks %g %g (unity)", at1, at2);
    CHECK(off < 0.1f, "formant between peaks %g", off);
    bk_formant_filter_set_param(&f, BK_FORMANT_FILTER_MIX, 0.0f);
    off = sine_gain(&f, ff_tick_g, 1000.0f);
    CHECK(fabsf(off - 1.0f) < 1e-4f, "formant mix 0 dry %g", off);
}

/* ── filter_bank ──────────────────────────────────────────────────── */

static float fb_tick_g(void *u, float x) { return bk_filter_bank_tick((bk_filter_bank *)u, x); }

static void test_filter_bank(void) {
    bk_test_unit_class(&bk_filter_bank_class);
    bk_filter_bank f;
    bk_filter_bank_init(&f, SR);
    for (int b = 0; b < 8; b++) bk_filter_bank_set_param(&f, BK_FILTER_BANK_BAND1 + b, 0.0f);
    bk_filter_bank_set_param(&f, BK_FILTER_BANK_BAND6, 1.0f);
    bk_filter_bank_set_param(&f, BK_FILTER_BANK_EMPHASIS, 0.7f / 1.7f);  /* gain 1 */
    float on = sine_gain(&f, fb_tick_g, bk_filter_bank_band_frequency(5));
    float off = sine_gain(&f, fb_tick_g, 320.0f);
    CHECK(fabsf(on - 1.0f) < 0.05f, "filter_bank band 6 at centre %g", on);
    CHECK(off < 0.02f, "filter_bank band 6 at 320 Hz %g", off);
}

/* ── vocoder ──────────────────────────────────────────────────────── */

static void test_vocoder(void) {
    bk_test_unit_class(&bk_vocoder_class);
    bk_vocoder v;
    bk_vocoder_init(&v, SR);
    /* Saw carrier; silent modulator → silence (mix 1). */
    float peak = 0.0f;
    double ph = 0.0;
    for (int i = 0; i < 24000; i++) {
        float car = (float)(2.0 * ph - 1.0);
        ph += 110.0 / SR; if (ph >= 1.0) ph -= 1.0;
        peak = fmaxf(peak, fabsf(bk_vocoder_tick(&v, car, 0.0f)));
    }
    CHECK(peak == 0.0f, "vocoder silent modulator → silence, got %g", peak);

    /* A 2560 Hz modulator opens only the band around 2560 Hz: the
     * carrier's 2560 Hz content passes, its 320 Hz content doesn't. */
    double e_hi = 0.0, e_lo = 0.0;
    for (int k = 0; k < 2; k++) {
        float hz = k ? 320.0f : 2560.0f;
        bk_vocoder_reset(&v);
        double e = 0.0;
        for (int i = 0; i < 48000; i++) {
            float t = (float)i / SR;
            float car = 0.5f * sinf(TWO_PI_F * hz * t);
            float mod = 0.5f * sinf(TWO_PI_F * 2560.0f * t);
            float y = bk_vocoder_tick(&v, car, mod);
            if (i >= 24000) e += (double)y * y;
        }
        if (k) e_lo = e; else e_hi = e;
    }
    CHECK(e_hi > 100.0 * e_lo && e_hi > 1.0, "vocoder band selectivity %g vs %g", e_hi, e_lo);

    /* Response: a slow setting lags a modulator onset. */
    float early[2];
    for (int k = 0; k < 2; k++) {
        bk_vocoder_set_param(&v, BK_VOCODER_RESPONSE, k ? 0.053f : 0.003f);
        bk_vocoder_reset(&v);
        double e = 0.0;
        for (int i = 0; i < 480; i++) {
            float s = 0.5f * sinf(TWO_PI_F * 640.0f * (float)i / SR);
            float y = bk_vocoder_tick(&v, s, s);
            e += (double)y * y;
        }
        early[k] = (float)e;
    }
    CHECK(early[0] > 3.0f * early[1], "vocoder response fast %g vs slow %g", early[0], early[1]);
}

/* ── phaser ───────────────────────────────────────────────────────── */

static float ph_tick_g(void *u, float x) { return bk_phaser_tick((bk_phaser *)u, x); }

static void test_phaser(void) {
    bk_test_unit_class(&bk_phaser_class);
    bk_phaser p;
    bk_phaser_init(&p, SR);
    /* Fully wet without feedback is an allpass: unity everywhere. */
    bk_phaser_set_param(&p, BK_PHASER_FEEDBACK, 0.0f);
    bk_phaser_set_param(&p, BK_PHASER_MIX, 1.0f);
    float a = sine_gain(&p, ph_tick_g, 300.0f), b = sine_gain(&p, ph_tick_g, 3000.0f);
    CHECK(fabsf(a - 1.0f) < 0.01f && fabsf(b - 1.0f) < 0.01f, "phaser allpass %g %g", a, b);
    /* At mix 0.5, find a deep notch somewhere between 50 Hz and 10 kHz,
     * and moving the sweep moves it. */
    bk_phaser_set_param(&p, BK_PHASER_MIX, 0.5f);
    float notch_hz[2];
    for (int k = 0; k < 2; k++) {
        bk_phaser_set_param(&p, BK_PHASER_SWEEP, k ? 0.8f : 0.3f);
        float best = 10.0f;
        notch_hz[k] = 0.0f;
        for (float hz = 50.0f; hz < 10000.0f; hz *= 1.03f) {
            bk_phaser_reset(&p);
            float g = sine_gain(&p, ph_tick_g, hz);
            if (g < best) { best = g; notch_hz[k] = hz; }
        }
        CHECK(best < 0.1f, "phaser notch depth %g at sweep %d", best, k);
    }
    CHECK(notch_hz[1] > 1.2f * notch_hz[0], "phaser sweep moves notch %g → %g",
          notch_hz[0], notch_hz[1]);
}

/* ── comb_resonator ───────────────────────────────────────────────── */

/* Lag (in [lo, hi]) of the autocorrelation maximum of x[0..n). */
static int best_lag(const float *x, int n, int lo, int hi) {
    int best = lo;
    double best_v = -1e30;
    for (int lag = lo; lag <= hi; lag++) {
        double acc = 0.0;
        for (int i = 0; i + lag < n; i++) acc += (double)x[i] * x[i + lag];
        if (acc > best_v) { best_v = acc; best = lag; }
    }
    return best;
}

static void test_comb_resonator(void) {
    bk_test_unit_class(&bk_comb_resonator_class);
    size_t size = bk_comb_resonator_memory_size(SR);
    void *mem = calloc(1, size);
    bk_comb_resonator c;
    CHECK(bk_comb_resonator_init(&c, SR, mem, size) == BK_OK, "comb init");
    bk_comb_resonator_set_param(&c, BK_COMB_RESONATOR_MIX, 1.0f);
    bk_comb_resonator_set_param(&c, BK_COMB_RESONATOR_DECAY, 1.0f);
    bk_comb_resonator_set_param(&c, BK_COMB_RESONATOR_DAMPING, 0.2f);

    static float buf[48000];
    /* note_on at 220 Hz, tune +12 → rings at 440 Hz. A short noise burst
     * excites it; the ring's period shows up in its autocorrelation. */
    bk_comb_resonator_class.note_on(&c, 220.0f, 1.0f);
    bk_comb_resonator_set_param(&c, BK_COMB_RESONATOR_TUNE, 12.0f);
    for (int i = 0; i < 12000; i++)
        buf[i] = bk_comb_resonator_tick(&c, i < 64 ? bk_test_noise() : 0.0f);
    int lag = best_lag(buf + 1000, 11000, 60, 400);
    float pk = 0.0f;
    for (int i = 6000; i < 12000; i++) pk = fmaxf(pk, fabsf(buf[i]));
    CHECK(pk > 0.01f, "comb still ringing %g", pk);
    /* 48000 / 440 = 109.1 samples */
    CHECK(abs(lag - 109) <= 1, "comb period %d samples, want ~109", lag);
    free(mem);
}

/* ── lowpass_gate ─────────────────────────────────────────────────── */

static void test_vocoder_ports(void) {
    const bk_port_info *c = bk_unit_input(&bk_vocoder_class, 0);
    const bk_port_info *m = bk_unit_input(&bk_vocoder_class, 1);
    CHECK(c && strcmp(c->id, "carrier") == 0, "vocoder input 0 is the carrier");
    CHECK(m && strcmp(m->id, "modulator") == 0, "vocoder input 1 is the modulator");
}

static void test_lowpass_gate(void) {
    bk_test_unit_class(&bk_lowpass_gate_class);
    bk_lowpass_gate g;
    bk_lowpass_gate_init(&g, SR);
    /* Untriggered: only the faint bleed gets through. */
    float pk = 0.0f;
    for (int i = 0; i < 4800; i++) {
        float x = 0.5f * sinf(TWO_PI_F * 220.0f * (float)i / SR);
        pk = fmaxf(pk, fabsf(bk_lowpass_gate_tick(&g, x)));
    }
    CHECK(pk < 0.001f, "lpg closed, peak %g", pk);

    /* Struck: opens fast, then decays. Longer decay keeps more tail. */
    double tail[2];
    for (int k = 0; k < 2; k++) {
        bk_lowpass_gate_set_param(&g, BK_LOWPASS_GATE_DECAY, k ? 0.3f : 0.02f);
        bk_lowpass_gate_reset(&g);
        bk_lowpass_gate_trigger(&g, 1.0f);
        float early = 0.0f;
        tail[k] = 0.0;
        for (int i = 0; i < 48000; i++) {
            float x = 0.5f * sinf(TWO_PI_F * 220.0f * (float)i / SR);
            float y = bk_lowpass_gate_tick(&g, x);
            if (i < 2400) early = fmaxf(early, fabsf(y));
            if (i >= 9600 && i < 19200) tail[k] += (double)y * y;
        }
        CHECK(early > 0.1f, "lpg opens on trigger, peak %g", early);
        CHECK(bk_lowpass_gate_get_level(&g) < 0.5f, "lpg level decays %g",
              bk_lowpass_gate_get_level(&g));
    }
    CHECK(tail[1] > 10.0 * tail[0], "lpg decay %g vs %g", tail[1], tail[0]);

    /* Darker as it fades: in filter mode (level fixed by offset), an
     * 8 kHz tone is far quieter with the gate nearly shut than open. */
    bk_lowpass_gate_set_param(&g, BK_LOWPASS_GATE_MODE, BK_LOWPASS_GATE_FILTER);
    float rms[2];
    for (int k = 0; k < 2; k++) {
        bk_lowpass_gate_set_param(&g, BK_LOWPASS_GATE_OFFSET, k ? 1.0f : 0.2f);
        bk_lowpass_gate_reset(&g);
        double acc = 0.0;
        for (int i = 0; i < 24000; i++) {
            float x = 0.3f * sinf(TWO_PI_F * 8000.0f * (float)i / SR);
            float y = bk_lowpass_gate_tick(&g, x);
            if (i >= 12000) acc += (double)y * y;
        }
        rms[k] = (float)sqrt(acc / 12000.0);
    }
    CHECK(rms[1] > 4.0f * rms[0], "lpg brightness tracks level: open %g, shut %g",
          rms[1], rms[0]);

    /* active: dark at rest, lit by a strike, dark again once the gain
     * has fallen 80 dB; the gate is then effectively shut. */
    bk_lowpass_gate_init(&g, SR);
    CHECK(!bk_lowpass_gate_active(&g), "lpg idle before a strike");
    bk_lowpass_gate_trigger(&g, 1.0f);
    CHECK(bk_lowpass_gate_active(&g), "lpg active right after a strike");
    int idle_at = -1;
    for (int i = 0; i < 20 * 48000 && idle_at < 0; i++) {
        bk_lowpass_gate_tick(&g, 0.0f);
        if (i == 4800) CHECK(bk_lowpass_gate_active(&g), "lpg still active 0.1 s in");
        if (!bk_lowpass_gate_active(&g)) idle_at = i;
    }
    CHECK(idle_at > 4800, "lpg goes idle after its decay (%d)", idle_at);
    pk = 0.0f;
    for (int i = 0; i < 4800; i++) {
        float x = 0.5f * sinf(TWO_PI_F * 220.0f * (float)i / SR);
        pk = fmaxf(pk, fabsf(bk_lowpass_gate_tick(&g, x)));
    }
    CHECK(pk < 0.001f, "lpg shut once idle, peak %g", pk);
}

void test_filters(void) {
    test_svf();
    test_parametric_eq();
    test_tilt_eq();
    test_dj_filter();
    test_formant_filter();
    test_filter_bank();
    test_vocoder();
    test_vocoder_ports();
    test_phaser();
    test_comb_resonator();
    test_lowpass_gate();
}
