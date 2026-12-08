/*
 * bk_snare — see include/bekkr/snare.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Mapping from the original 0..100 controls (n = control / 100):
 *   tune          60 · 10^n Hz
 *   shape, noise  n
 *   cutoff        200 · 60^n Hz
 *   resonance     n  (Q = 0.5 + 5.5 · n)
 *   filter_sweep  36 · n st (0..3 octaves)
 *   pitch_sweep   24 · n st (0..2 octaves)
 *   decay         0.008 + 1.492 · n² s
 *
 * Sample-rate notes: the cutoff ceiling is 0.45 × 44.1 kHz (lower at
 * rates below 44.1 kHz), and the noise is scaled by sqrt(sr / 44.1 kHz)
 * so its filtered level matches the 44.1 kHz voicing. Both are no-ops
 * at 44.1 kHz.
 */
#include <string.h>

#include "drum_common.h"
#include "dsp_filter.h"
#include "bekkr/snare.h"

#define DEFAULT_SEED 0x5A4E0001u

static const bk_param_info k_params[BK_SNARE_NUM_PARAMS] = {
    { "tune", "Tune", "Hz",
      "Oscillator pitch: low for toms and deep snares, high for clangs.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 60.0f, 600.0f, 150.71319f, 0, NULL },
    { "shape", "Shape", "",
      "Oscillator drive, from a pure sine (0) to a driven near-square (1).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.25f, 0, NULL },
    { "noise", "Noise", "",
      "Tone/noise balance (equal-power): 0 is all oscillator (tom), 1 is "
      "all noise (snare wires, hats); in between is a classic snare.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.65f, 0, NULL },
    { "cutoff", "Cutoff", "Hz",
      "Resting lowpass cutoff the filter sweep falls back to. Lower is "
      "darker and thuddier.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 200.0f, 12000.0f, 3513.4670f, 0, NULL },
    { "resonance", "Resonance", "",
      "Filter emphasis (Q 0.5 .. 6). High values ring metallically, "
      "especially with little noise.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.2f, 0, NULL },
    { "filter_sweep", "Filter Sweep", "st",
      "How far above the cutoff the filter opens at the hit before closing "
      "(in about 150 ms). More sweep is a brighter, snappier attack.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 36.0f, 21.6f, 0, NULL },
    { "pitch_sweep", "Pitch Sweep", "st",
      "How far above the tune the pitch starts before dropping (in about "
      "30 ms). Raise it for toms and zaps.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 24.0f, 6.0f, 0, NULL },
    { "decay", "Decay", "s",
      "Amp envelope time constant: 0.008 is a tick, 0.2 a snappy snare, "
      "1.5 a long ringing hit.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.008f, 1.5f, 0.19077f, 0, NULL },
};

static void update_derived(bk_snare *s, int param) {
    if (param < 0 || param == BK_SNARE_DECAY)
        s->amp_coef = bk_onepole_tau(s->params[BK_SNARE_DECAY], s->sample_rate);
    if (param < 0) {
        s->filt_coef = bk_onepole_tau(0.150, s->sample_rate);
        s->pitch_coef = bk_onepole_tau(0.030, s->sample_rate);
    }
}

bk_status bk_snare_init(bk_snare *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    s->seed = DEFAULT_SEED;
    s->noise_gain = bk_drum_noise_gain(sample_rate);
    s->max_hz = bk_drum_max_hz(sample_rate);
    for (int i = 0; i < BK_SNARE_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s, -1);
    bk_snare_reset(s);
    return BK_OK;
}

void bk_snare_reset(bk_snare *s) {
    s->phase = 0.0;
    s->amp = s->filt_env = s->pitch_env = 0.0;
    s->svf[0] = s->svf[1] = 0.0;
    s->rng = s->seed;
}

void bk_snare_set_param(bk_snare *s, int param, float value) {
    if (param < 0 || param >= BK_SNARE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s, param);
}

float bk_snare_get_param(const bk_snare *s, int param) {
    if (param < 0 || param >= BK_SNARE_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_snare_seed(bk_snare *s, uint32_t seed) {
    s->seed = seed ? seed : DEFAULT_SEED;
    s->rng = s->seed;
}

void bk_snare_trigger(bk_snare *s, float velocity) {
    s->phase = 0.0;
    s->pitch_env = 1.0;
    s->filt_env = 1.0;
    s->amp = bk_drum_velocity(velocity);
}

float bk_snare_tick(bk_snare *s) {
    if (s->amp < BK_DRUM_SILENT) return 0.0f;
    const float *p = s->params;

    double sweep_oct = (double)p[BK_SNARE_PITCH_SWEEP] / 12.0;
    double freq = (double)p[BK_SNARE_TUNE] * pow(2.0, s->pitch_env * sweep_oct);
    double dt = freq / s->sample_rate;

    double tone = bk_drum_shaped_sine(s->phase, p[BK_SNARE_SHAPE]);
    double noise = bk_drum_noise(&s->rng) * s->noise_gain;

    double noise_n = p[BK_SNARE_NOISE];
    double mix = tone * cos(noise_n * BK_PI * 0.5) + noise * sin(noise_n * BK_PI * 0.5);

    double fsweep_oct = (double)p[BK_SNARE_FILTER_SWEEP] / 12.0;
    double cutoff = (double)p[BK_SNARE_CUTOFF] * pow(2.0, s->filt_env * fsweep_oct);
    if (cutoff > s->max_hz) cutoff = s->max_hz;
    if (cutoff < 20.0) cutoff = 20.0;

    double q = 0.5 + (double)p[BK_SNARE_RESONANCE] * 5.5;
    double k = 1.0 / q;
    double g = tan(BK_PI * cutoff / s->sample_rate);
    double v1, v2;
    dsp_svf_tick_gk(s->svf, mix, g, k, &v1, &v2);
    double lp = tanh(v2 * 1.2);   /* soft-clip the resonant peaks */

    double out = lp * s->amp;

    s->phase += dt;
    if (s->phase >= 1.0) s->phase -= 1.0;

    s->amp -= s->amp_coef * s->amp;
    s->filt_env -= s->filt_coef * s->filt_env;
    s->pitch_env -= s->pitch_coef * s->pitch_env;
    return (float)out;
}

void bk_snare_process(bk_snare *s, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_snare_tick(s);
}

int bk_snare_active(const bk_snare *s) {
    return s->amp >= BK_DRUM_SILENT;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_snare_init((bk_snare *)u, sr);
}
static void  g_reset(void *u) { bk_snare_reset((bk_snare *)u); }
static void  g_set(void *u, int p, float v) { bk_snare_set_param((bk_snare *)u, p, v); }
static float g_get(const void *u, int p) { return bk_snare_get_param((const bk_snare *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_snare_process((bk_snare *)u, out[0], n);
}
static void  g_seed(void *u, uint32_t seed) { bk_snare_seed((bk_snare *)u, seed); }
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz;
    bk_snare_trigger((bk_snare *)u, vel);
}

static int   g_active(const void *u) { return bk_snare_active((const bk_snare *)u); }

const bk_unit_class bk_snare_class = {
    .id = "snare",
    .name = "Snare / Percussion Voice",
    .category = "drum",
    .description = "Tuned oscillator and noise through a resonant lowpass, with "
        "separate amp, filter and pitch envelopes: snappy snares, toms, metallic "
        "clangs and zaps.",
    .references = "A. Simper, \"Solving the continuous SVF equations using "
        "trapezoidal integration and equivalent currents\", technical paper.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_SNARE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_snare),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .active = g_active,
    .seed = g_seed,
};
