/*
 * bk_resonator — see include/bekkr/resonator.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/resonator.h"

static const bk_param_info k_params[BK_RESONATOR_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Centre pitch. Notes set it; use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 20.0f, 20000.0f, 440.0f, 0, NULL },
    { "q", "Q", "",
      "Narrowness: 1 to 2 is wide and breathy, 8 a resonant whisper, 64 a narrow, "
      "almost pure whistle.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.5f, 64.0f, 8.0f, 0, NULL },
    { "glide", "Glide", "s",
      "Portamento time constant when a note moves legato (or the frequency is set). "
      "0 jumps.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 2.0f, 0.0f, 0, NULL },
};

static void compute_coefs(bk_resonator *r, double freq) {
    double f = freq;
    double fmax = 0.45 * r->sample_rate;
    if (f > fmax) f = fmax;
    double g = tan(BK_PI * f / r->sample_rate);
    r->a1 = 1.0 / (1.0 + g * (g + r->k));
    r->a2 = g * r->a1;
    r->a3 = g * r->a2;
    r->coef_freq = freq;
}

static void update_derived(bk_resonator *r, int param) {
    const int all = param < 0;
    if (all || param == BK_RESONATOR_GLIDE)
        r->glide_coef = voice_glide_coef(r->params[BK_RESONATOR_GLIDE], r->sample_rate);
    if (all || param == BK_RESONATOR_Q) {
        double q = r->params[BK_RESONATOR_Q];
        r->k = 1.0 / q;
        r->out_gain = 1.0 / sqrt(q);
        compute_coefs(r, r->freq > 0.0 ? r->freq : r->params[BK_RESONATOR_FREQUENCY]);
    }
}

bk_status bk_resonator_init(bk_resonator *r, float sample_rate) {
    if (!r || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(r, 0, sizeof(*r));
    r->sample_rate = sample_rate;
    for (int i = 0; i < BK_RESONATOR_NUM_PARAMS; i++) r->params[i] = k_params[i].def;
    update_derived(r, -1);
    bk_resonator_reset(r);
    return BK_OK;
}

void bk_resonator_reset(bk_resonator *r) {
    r->ic1 = r->ic2 = 0.0;
    r->note = 0.0f;
    r->freq = r->params[BK_RESONATOR_FREQUENCY];
    compute_coefs(r, r->freq);
}

void bk_resonator_set_param(bk_resonator *r, int param, float value) {
    if (param < 0 || param >= BK_RESONATOR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == r->params[param]) return;
    r->params[param] = v;
    update_derived(r, param);
}

float bk_resonator_get_param(const bk_resonator *r, int param) {
    if (param < 0 || param >= BK_RESONATOR_NUM_PARAMS) return 0.0f;
    return r->params[param];
}

void bk_resonator_note_on(bk_resonator *r, float frequency, float velocity) {
    (void)velocity;
    if (!(frequency > 0.0f)) return;
    bk_resonator_set_param(r, BK_RESONATOR_FREQUENCY, frequency);
    if (r->note <= 0.0f) r->freq = r->params[BK_RESONATOR_FREQUENCY];
    r->note = frequency;
}

void bk_resonator_note_off(bk_resonator *r) {
    r->note = 0.0f;
}

float bk_resonator_tick(bk_resonator *r, float in) {
    double target = r->params[BK_RESONATOR_FREQUENCY];
    if (r->freq != target) {
        r->freq = voice_glide(r->freq, target, r->glide_coef);
        if (fabs(r->freq - target) < 1e-7 * target) r->freq = target;
    }
    if (r->freq != r->coef_freq) compute_coefs(r, r->freq);

    double v3 = (double)in - r->ic2;
    double v1 = r->a1 * r->ic1 + r->a2 * v3;
    double v2 = r->ic2 + r->a2 * r->ic1 + r->a3 * v3;
    r->ic1 = 2.0 * v1 - r->ic1;
    r->ic2 = 2.0 * v2 - r->ic2;
    return (float)(v1 * r->out_gain);
}

void bk_resonator_process(bk_resonator *r, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_resonator_tick(r, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_resonator_init((bk_resonator *)u, sr);
}
static void  g_reset(void *u) { bk_resonator_reset((bk_resonator *)u); }
static void  g_set(void *u, int p, float v) { bk_resonator_set_param((bk_resonator *)u, p, v); }
static float g_get(const void *u, int p) { return bk_resonator_get_param((const bk_resonator *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_resonator_process((bk_resonator *)u, in[0], out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_resonator_note_on((bk_resonator *)u, hz, vel); }
/* Note contract: only the held note frees the resonator. */
static void  g_note_off(void *u, float hz) {
    bk_resonator *r = (bk_resonator *)u;
    if (r->note > 0.0f && bk_same_note(hz, r->note)) bk_resonator_note_off(r);
}

const bk_unit_class bk_resonator_class = {
    .id = "resonator",
    .name = "Tuned Resonator",
    .category = "filter",
    .description = "Resonant band-pass tuned by notes, with legato glide: turns noise "
        "into breathy, whispering or whistling pitched tones, or rings audio at the "
        "played pitch.",
    .references = "A. Simper, \"Linear trap integrated state variable filter\", "
        "Cytomic technical paper, 2013.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_RESONATOR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_resonator),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
};
