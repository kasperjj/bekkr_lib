/*
 * bk_ring_modulator — see include/bekkr/ring_modulator.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI range: freq 0..127 → 0.5·10000^(freq/127) Hz,
 * now set directly in Hz.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/ring_modulator.h"

static const char *const k_waveforms[] = { "sine", "triangle", "saw", "square" };

static const bk_param_info k_params[BK_RING_MODULATOR_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Carrier frequency. Below ~20 Hz it is a tremolo or chop; at audio "
      "rates it creates metallic, bell-like sum and difference tones.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.5f, 5000.0f, 191.27f, 0, NULL },
    { "waveform", "Waveform", "",
      "Carrier shape: sine is the pure ring-mod sound, triangle is "
      "similar but slightly richer, saw and square add harsher, buzzier "
      "sidebands (square at low rates is a hard on/off chop).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 3.0f, 0.0f, 4, k_waveforms },
    { "mix", "Mix", "",
      "Dry/ring balance: 0 is dry only, 1 is the modulated signal only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_ring_modulator *m) {
    m->dt = (double)m->params[BK_RING_MODULATOR_FREQUENCY] / m->sample_rate;
    m->shape = (int)m->params[BK_RING_MODULATOR_WAVEFORM];
}

bk_status bk_ring_modulator_init(bk_ring_modulator *m, float sample_rate) {
    if (!m || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(m, 0, sizeof(*m));
    m->sample_rate = sample_rate;
    for (int i = 0; i < BK_RING_MODULATOR_NUM_PARAMS; i++) m->params[i] = k_params[i].def;
    update_derived(m);
    return BK_OK;
}

void bk_ring_modulator_reset(bk_ring_modulator *m) {
    m->phase = 0.0;
}

void bk_ring_modulator_set_param(bk_ring_modulator *m, int param, float value) {
    if (param < 0 || param >= BK_RING_MODULATOR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == m->params[param]) return;
    m->params[param] = v;
    update_derived(m);
}

float bk_ring_modulator_get_param(const bk_ring_modulator *m, int param) {
    if (param < 0 || param >= BK_RING_MODULATOR_NUM_PARAMS) return 0.0f;
    return m->params[param];
}

float bk_ring_modulator_tick(bk_ring_modulator *m, float input) {
    double phase = m->phase, dt = m->dt;
    double carrier;
    switch (m->shape) {
    case BK_RING_MODULATOR_SINE:
        carrier = sin(BK_TWO_PI * phase);
        break;
    case BK_RING_MODULATOR_TRIANGLE:
        carrier = (phase < 0.5) ? (4.0 * phase - 1.0) : (3.0 - 4.0 * phase);
        break;
    case BK_RING_MODULATOR_SAW:
        carrier = 2.0 * phase - 1.0 - bk_polyblep(phase, dt);
        break;
    default: {
        carrier = (phase < 0.5) ? 1.0 : -1.0;
        carrier += bk_polyblep(phase, dt);
        double p2 = phase + 0.5;
        if (p2 >= 1.0) p2 -= 1.0;
        carrier -= bk_polyblep(p2, dt);
        break;
    }
    }

    double in = (double)input;
    double mix = m->params[BK_RING_MODULATOR_MIX];
    double out = in * (1.0 - mix) + in * carrier * mix;

    phase += dt;
    if (phase >= 1.0) phase -= 1.0;
    m->phase = phase;
    return (float)out;
}

void bk_ring_modulator_process(bk_ring_modulator *m, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_ring_modulator_tick(m, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_ring_modulator_init((bk_ring_modulator *)u, sr);
}
static void  g_reset(void *u) { bk_ring_modulator_reset((bk_ring_modulator *)u); }
static void  g_set(void *u, int p, float v) {
    bk_ring_modulator_set_param((bk_ring_modulator *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_ring_modulator_get_param((const bk_ring_modulator *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_ring_modulator_process((bk_ring_modulator *)u, in[0], out[0], n);
}

const bk_unit_class bk_ring_modulator_class = {
    .id = "ring_modulator",
    .name = "Ring Modulator",
    .category = "modulation",
    .description = "Multiplies the input by an internal carrier: tremolo and chop at "
        "sub-audio frequencies, clangorous bell-like tones at audio rates.",
    .references = "V. Valimaki and A. Huovilainen, \"Antialiasing oscillators in "
        "subtractive synthesis\", IEEE Signal Processing Magazine 24(2), 2007.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_RING_MODULATOR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_ring_modulator),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
