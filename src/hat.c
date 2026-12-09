/*
 * bk_hat — see include/bekkr/hat.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Mapping from the original 0..100 controls (n = control / 100):
 *   tune       -12 + 36 · n st (the original's -1..+2 octaves)
 *   decay      0.01 + 1.49 · n² s
 *   noise      n
 *   highpass   200 · 40^n Hz
 *   tone       1000 · 14^n Hz
 *   resonance  n  (Q = 0.7 + 11.3 · n)
 *
 * The squares are deliberately naive (no band-limiting): their aliasing
 * is part of the 44.1 kHz voicing and the bandpass tames most of it.
 * Sample-rate notes: filter frequencies are capped at 0.45 × 44.1 kHz
 * (lower below 44.1 kHz), and the noise is scaled by sqrt(sr / 44.1 kHz)
 * so its filtered level matches the 44.1 kHz voicing. Both are no-ops
 * at 44.1 kHz.
 */
#include <string.h>

#include "drum_common.h"
#include "dsp_filter.h"
#include "bekkr/hat.h"

#define DEFAULT_SEED 0x4A740001u

static const double k_base_freqs[6] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };

static const bk_param_info k_params[BK_HAT_NUM_PARAMS] = {
    { "tune", "Tune", "st",
      "Transposes the whole metallic oscillator stack. Down for trashy, "
      "gong-like cymbals, up for thin, glassy ticks.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 24.0f, 6.0f, 0, NULL },
    { "decay", "Decay", "s",
      "Amp envelope time constant: 0.01 .. 0.1 for closed hats, 0.2 .. 0.5 "
      "for open hats, up to 1.5 for splashes and rides.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 1.5f, 0.0696f, 0, NULL },
    { "noise", "Noise", "",
      "Blend from the ringy square stack (0) to white noise (1), for a "
      "softer, washier cymbal.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "highpass", "Highpass", "Hz",
      "Strips low body. Higher is thinner and sizzlier.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 200.0f, 8000.0f, 1829.2202f, 0, NULL },
    { "tone", "Tone", "Hz",
      "Centre of the resonant bandpass: where the shimmer sits.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1000.0f, 14000.0f, 5558.8278f, 0, NULL },
    { "resonance", "Resonance", "",
      "Bandpass emphasis (Q 0.7 .. 12): brings out a ringing, pitched peak "
      "at the tone frequency. Level is compensated.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

static void update_derived(bk_hat *h, int param) {
    const int all = param < 0;
    const float *p = h->params;
    double sr = h->sample_rate;
    if (all || param == BK_HAT_TUNE) {
        double mult = pow(2.0, (double)p[BK_HAT_TUNE] / 12.0);
        for (int i = 0; i < 6; i++) h->dt[i] = k_base_freqs[i] * mult / sr;
    }

    if (all || param == BK_HAT_HIGHPASS) {
        double hp = p[BK_HAT_HIGHPASS];
        if (hp > h->max_hz) hp = h->max_hz;
        h->g_hp = tan(BK_PI * hp / sr);
    }

    if (all || param == BK_HAT_RESONANCE) {
        double q = 0.7 + (double)p[BK_HAT_RESONANCE] * 11.3;
        h->k_bp = 1.0 / q;
        h->sqrt_q = sqrt(q);
    }
    if (all || param == BK_HAT_TONE) {
        double bp = p[BK_HAT_TONE];
        if (bp > h->max_hz) bp = h->max_hz;
        h->g_bp = tan(BK_PI * bp / sr);
    }

    if (all || param == BK_HAT_DECAY)
        h->amp_coef = bk_onepole_tau(p[BK_HAT_DECAY], sr);
}

bk_status bk_hat_init(bk_hat *h, float sample_rate) {
    if (!h || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(h, 0, sizeof(*h));
    h->sample_rate = sample_rate;
    h->seed = DEFAULT_SEED;
    h->noise_gain = bk_drum_noise_gain(sample_rate);
    h->max_hz = bk_drum_max_hz(sample_rate);
    for (int i = 0; i < BK_HAT_NUM_PARAMS; i++) h->params[i] = k_params[i].def;
    update_derived(h, -1);
    bk_hat_reset(h);
    return BK_OK;
}

void bk_hat_reset(bk_hat *h) {
    for (int i = 0; i < 6; i++) h->phases[i] = 0.0;
    h->amp = 0.0;
    h->hp[0] = h->hp[1] = h->bp[0] = h->bp[1] = 0.0;
    h->rng = h->seed;
}

void bk_hat_set_param(bk_hat *h, int param, float value) {
    if (param < 0 || param >= BK_HAT_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == h->params[param]) return;
    h->params[param] = v;
    update_derived(h, param);
}

float bk_hat_get_param(const bk_hat *h, int param) {
    if (param < 0 || param >= BK_HAT_NUM_PARAMS) return 0.0f;
    return h->params[param];
}

void bk_hat_seed(bk_hat *h, uint32_t seed) {
    h->seed = seed ? seed : DEFAULT_SEED;
    h->rng = h->seed;
}

void bk_hat_trigger(bk_hat *h, float velocity) {
    /* Phases keep running so successive hits stay lively. */
    h->amp = bk_drum_velocity(velocity);
}

float bk_hat_tick(bk_hat *h) {
    if (h->amp < BK_DRUM_SILENT) return 0.0f;

    double stack = 0.0;
    for (int i = 0; i < 6; i++) {
        h->phases[i] += h->dt[i];
        if (h->phases[i] >= 1.0) h->phases[i] -= 1.0;
        stack += (h->phases[i] < 0.5) ? 1.0 : -1.0;
    }
    stack /= 6.0;

    double noise = bk_drum_noise(&h->rng) * h->noise_gain;
    double noise_n = h->params[BK_HAT_NOISE];
    double mix = stack * cos(noise_n * BK_PI * 0.5) + noise * sin(noise_n * BK_PI * 0.5);

    const double k_hp = 1.0 / 0.7;
    double v1, v2;
    dsp_svf_tick_gk(h->hp, mix, h->g_hp, k_hp, &v1, &v2);
    double hp_out = mix - k_hp * v1 - v2;

    dsp_svf_tick_gk(h->bp, hp_out, h->g_bp, h->k_bp, &v1, &v2);
    double bp_out = tanh(v1 / h->sqrt_q * 1.2);

    double out = bp_out * h->amp;
    h->amp -= h->amp_coef * h->amp;
    return (float)out;
}

void bk_hat_process(bk_hat *h, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_hat_tick(h);
}

int bk_hat_active(const bk_hat *h) {
    return h->amp >= BK_DRUM_SILENT;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_hat_init((bk_hat *)u, sr);
}
static void  g_reset(void *u) { bk_hat_reset((bk_hat *)u); }
static void  g_set(void *u, int p, float v) { bk_hat_set_param((bk_hat *)u, p, v); }
static float g_get(const void *u, int p) { return bk_hat_get_param((const bk_hat *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_hat_process((bk_hat *)u, out[0], n);
}
static void  g_seed(void *u, uint32_t seed) { bk_hat_seed((bk_hat *)u, seed); }
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz;
    bk_hat_trigger((bk_hat *)u, vel);
}

static int   g_active(const void *u) { return bk_hat_active((const bk_hat *)u); }

const bk_unit_class bk_hat_class = {
    .id = "hat",
    .name = "Hi-Hat / Cymbal",
    .category = "drum",
    .description = "Classic analog drum machine hi-hat: six inharmonic square "
        "oscillators, optionally blended with noise, through a highpass and a "
        "resonant bandpass. Closed hats to open hats and splashes.",
    .references = "A. Simper, \"Solving the continuous SVF equations using "
        "trapezoidal integration and equivalent currents\", technical paper.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_HAT_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_hat),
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
