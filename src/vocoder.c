/*
 * bk_vocoder — see include/bekkr/vocoder.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls:
 *   response = (3 + 0.5 · (100 − speed)) ms (default speed 40 → 33 ms)
 *   q        = 2 + 0.1 · width (default 50 → 7)
 *   mix      = p/100
 * The envelope release coefficient is a quarter of the attack
 * coefficient at 44.1 kHz, rescaled to keep its time constant at other
 * rates. The original read the modulator one sample late (a side effect
 * of cross-chain routing); here both inputs are used in the same frame.
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/vocoder.h"

static const double k_freqs[BK_VOCODER_BANDS] = {
    80.0, 160.0, 320.0, 640.0, 1280.0, 2560.0, 5120.0, 10240.0
};

static const bk_param_info k_params[BK_VOCODER_NUM_PARAMS] = {
    { "response", "Response", "s",
      "How fast the bands follow the modulator. Short is articulate and "
      "crisp on consonants; long is a washy blur.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.003f, 0.053f, 0.033f, 0, NULL },
    { "q", "Q", "",
      "Band sharpness, from broad painted strokes to narrow, vowel-like "
      "bands.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 2.0f, 12.0f, 7.0f, 0, NULL },
    { "mix", "Mix", "",
      "Balance between the dry carrier (0) and the vocoded sound (1).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_vocoder *v, int param) {
    const int all = param < 0;
    if (all || param == BK_VOCODER_Q) {
        double inv_q = 1.0 / (double)v->params[BK_VOCODER_Q];
        for (int b = 0; b < BK_VOCODER_BANDS; b++) dsp_svf_make(v->coef[b], v->g[b], inv_q);
    }
    if (all || param == BK_VOCODER_RESPONSE) {
        double resp = v->params[BK_VOCODER_RESPONSE];
        v->attack = bk_onepole_tau(resp, v->sample_rate);
        v->release = bk_onepole_rescale(0.25 * bk_onepole_tau(resp, BK_REF_RATE), v->sample_rate);
    }
}

bk_status bk_vocoder_init(bk_vocoder *v, float sample_rate) {
    if (!v || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(v, 0, sizeof(*v));
    v->sample_rate = sample_rate;
    for (int b = 0; b < BK_VOCODER_BANDS; b++)
        v->g[b] = dsp_svf_g(k_freqs[b], sample_rate, 0.45);
    for (int i = 0; i < BK_VOCODER_NUM_PARAMS; i++) v->params[i] = k_params[i].def;
    update_derived(v, -1);
    return BK_OK;
}

void bk_vocoder_reset(bk_vocoder *v) {
    memset(v->mod_ic, 0, sizeof(v->mod_ic));
    memset(v->car_ic, 0, sizeof(v->car_ic));
    memset(v->env, 0, sizeof(v->env));
}

void bk_vocoder_set_param(bk_vocoder *v, int param, float value) {
    if (param < 0 || param >= BK_VOCODER_NUM_PARAMS) return;
    float x = bk_param_sanitize(&k_params[param], value);
    if (x == v->params[param]) return;
    v->params[param] = x;
    update_derived(v, param);
}

float bk_vocoder_get_param(const bk_vocoder *v, int param) {
    if (param < 0 || param >= BK_VOCODER_NUM_PARAMS) return 0.0f;
    return v->params[param];
}

float bk_vocoder_tick(bk_vocoder *v, float carrier, float modulator) {
    double in = (double)carrier, modu = (double)modulator;
    double wet = 0.0;
    for (int b = 0; b < BK_VOCODER_BANDS; b++) {
        const double *c = v->coef[b];
        double v1, v2;
        dsp_svf_tick(c, v->mod_ic[b], modu, &v1, &v2);
        double bm = fabs(v1 * c[DSP_SVF_K]);
        v->env[b] += ((bm > v->env[b]) ? v->attack : v->release) * (bm - v->env[b]);
        dsp_svf_tick(c, v->car_ic[b], in, &v1, &v2);
        wet += (v1 * c[DSP_SVF_K]) * v->env[b];
    }
    wet *= 8.0;   /* make-up: band envelopes run well under unity */
    double mix = v->params[BK_VOCODER_MIX];
    return (float)(in * (1.0 - mix) + wet * mix);
}

void bk_vocoder_process(bk_vocoder *v, const float *carrier, const float *modulator,
                        float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_vocoder_tick(v, carrier[i], modulator[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_vocoder_init((bk_vocoder *)u, sr);
}
static void  g_reset(void *u) { bk_vocoder_reset((bk_vocoder *)u); }
static void  g_set(void *u, int p, float v) { bk_vocoder_set_param((bk_vocoder *)u, p, v); }
static float g_get(const void *u, int p) { return bk_vocoder_get_param((const bk_vocoder *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_vocoder_process((bk_vocoder *)u, in[0], in[1], out[0], n);
}

static const bk_port_info k_inputs[2] = {
    { "carrier", "Carrier", "",
      "The sound you hear: give it harmonic content to carve (saws, noise, chords).",
      BK_PORT_AUDIO, -1.0f, 1.0f },
    { "modulator", "Modulator", "",
      "The sound whose spectral shape and rhythm the carrier takes on (voice, drums). "
      "Not heard directly.",
      BK_PORT_AUDIO, -1.0f, 1.0f },
};

const bk_unit_class bk_vocoder_class = {
    .id = "vocoder",
    .name = "Vocoder",
    .category = "filter",
    .description = "Eight-band vocoder: input 1 is the carrier (the timbre you hear), "
        "input 2 the modulator whose spectral shape and rhythm it takes on. Makes "
        "synths talk and noise breathe.",
    .references = "H. Dudley, \"Remaking speech\", J. Acoust. Soc. Am. 11(2), 1939. "
        "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 2,
    .num_outputs = 1,
    .inputs = k_inputs,
    .num_params = BK_VOCODER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_vocoder),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
