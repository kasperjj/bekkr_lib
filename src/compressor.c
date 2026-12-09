/*
 * bk_compressor — see include/bekkr/compressor.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (default in brackets):
 *   threshold  p/100 as linear amplitude, floored at 0.01 → dB [70 → -3.098]
 *   ratio      1..20 unchanged                             [4]
 *   attack     0.1 + (p-1)/99·49.9 ms                       [10 → 4.636 ms]
 *   release    10 + (p-1)/99·990 ms                         [40 → 400 ms]
 */
#include <string.h>

#include "dsp_filter.h"
#include "dynamics_common.h"
#include "bekkr/compressor.h"

#define KNEE_DB 6.0

static const char *const k_sidechain[2] = { "Self", "Key" };

static const bk_param_info k_params[BK_COMPRESSOR_NUM_PARAMS] = {
    { "threshold", "Threshold", "dB",
      "Level above which compression starts. Lower values squeeze more of "
      "the signal.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -40.0f, 0.0f, -3.0980392f, 0, NULL },
    { "ratio", "Ratio", "",
      "How hard it pushes back once over the threshold: 2 is gentle, 4 is "
      "firm, 20 is close to limiting.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 1.0f, 20.0f, 4.0f, 0, NULL },
    { "attack", "Attack", "s",
      "How fast it clamps down. Slow lets the front of each hit punch "
      "through; fast pins transients.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0001f, 0.05f, 0.0046364f, 0, NULL },
    { "release", "Release", "s",
      "How fast it lets go. Short pumps with the rhythm, long smooths "
      "everything into one level.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 1.0f, 0.4f, 0, NULL },
    { "sidechain", "Sidechain", "",
      "What the detector listens to: the signal itself, or the key input "
      "(another sound pushes this one down, e.g. a kick ducking a bass). Keyed, "
      "there is no makeup gain: between hits the signal passes unchanged.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_sidechain },
    { "key_filter", "Key Filter", "Hz",
      "High-pass on what the detector hears, so low end doesn't drive the "
      "compression. 20 is off.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 20.0f, 500.0f, 20.0f, 0, NULL },
};

static void update_derived(bk_compressor *c, int param) {
    const int all = param < 0;
    c->use_key = c->params[BK_COMPRESSOR_SIDECHAIN] >= 0.5f;
    if (all || param == BK_COMPRESSOR_KEY_FILTER) {
        c->filter_key = c->params[BK_COMPRESSOR_KEY_FILTER] > 20.5f;
        dsp_biquad_make(c->key_hp, DSP_BQ_HIGHPASS, c->params[BK_COMPRESSOR_KEY_FILTER],
                        DSP_BUTTERWORTH_Q, 0.0, c->sample_rate);
    }
    double sr = c->sample_rate;
    c->thr_db = c->params[BK_COMPRESSOR_THRESHOLD];
    c->ratio = c->params[BK_COMPRESSOR_RATIO];
    if (all || param == BK_COMPRESSOR_ATTACK)
        c->atk_coef = bk_onepole_tau((double)c->params[BK_COMPRESSOR_ATTACK], sr);
    if (all || param == BK_COMPRESSOR_RELEASE)
        c->rel_coef = bk_onepole_tau((double)c->params[BK_COMPRESSOR_RELEASE], sr);
    /* Partial static makeup: 40% of the reduction a full-scale signal
     * would get, so the level stays roughly put without the pumping of
     * full auto-makeup. */
    c->makeup_db = 0.4 * (-c->thr_db) * (1.0 - 1.0 / c->ratio);
    /* Keyed, the signal isn't squeezing itself: between hits it should
     * pass at its own level, so no makeup. */
    if (c->use_key) c->makeup_db = 0.0;
}

bk_status bk_compressor_init(bk_compressor *c, float sample_rate) {
    if (!c || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    for (int i = 0; i < BK_COMPRESSOR_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    update_derived(c, -1);
    bk_gr_meter_init(&c->gr_meter, sample_rate);
    return BK_OK;
}

void bk_compressor_reset(bk_compressor *c) {
    bk_gr_meter_clear(&c->gr_meter);
    c->env = 0.0;
    c->key_state[0] = c->key_state[1] = 0.0;
}

void bk_compressor_set_param(bk_compressor *c, int param, float value) {
    if (param < 0 || param >= BK_COMPRESSOR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    update_derived(c, param);
}

float bk_compressor_get_param(const bk_compressor *c, int param) {
    if (param < 0 || param >= BK_COMPRESSOR_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

float bk_compressor_tick(bk_compressor *c, float input) {
    return bk_compressor_tick_key(c, input, input);
}

float bk_compressor_tick_key(bk_compressor *c, float input, float key) {
    double det = c->use_key ? (double)key : (double)input;
    if (!(det == det)) det = 0.0;
    if (c->filter_key) det = dsp_biquad_tick(c->key_hp, c->key_state, det);
    /* Peak follower with asymmetric attack/release. */
    double abs_in = fabs(det);
    double coef = (abs_in > c->env) ? c->atk_coef : c->rel_coef;
    c->env += coef * (abs_in - c->env);

    /* Soft-knee gain reduction in dB. */
    double gr_db = bk_dyn_knee_gr_db(20.0 * log10(c->env + 1e-9), c->thr_db, c->ratio,
                                     KNEE_DB);

    double gain = pow(10.0, (c->makeup_db - gr_db) / 20.0);
    bk_gr_meter_tick_db(&c->gr_meter, (float)gr_db);
    return (float)((double)input * gain);
}

void bk_compressor_process(bk_compressor *c, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_compressor_tick_key(c, in[i], in[i]);
}

void bk_compressor_process_key(bk_compressor *c, const float *in, const float *key,
                               float *out, int frames) {
    if (!key) key = in;
    for (int i = 0; i < frames; i++) out[i] = bk_compressor_tick_key(c, in[i], key[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_compressor_init((bk_compressor *)u, sr);
}
static void  g_reset(void *u) { bk_compressor_reset((bk_compressor *)u); }
static void  g_set(void *u, int p, float v) { bk_compressor_set_param((bk_compressor *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_compressor_get_param((const bk_compressor *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_compressor_process_key((bk_compressor *)u, in[0], in[1], out[0], n);
}

static const bk_port_info k_inputs[2] = {
    { "in", "In", "", "The signal to compress.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "key", "Key", "", "Sidechain: what the detector hears when sidechain is key.",
      BK_PORT_KEY, -1.0f, 1.0f },
};

static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index != 0) return NULL;
    *kind = BK_METER_GAIN_REDUCTION;
    return &((bk_compressor *)u)->gr_meter;
}

const bk_unit_class bk_compressor_class = {
    .id = "compressor",
    .name = "Compressor",
    .category = "dynamics",
    .description = "Soft-knee compressor for one voice or track: threshold, ratio, "
        "attack and release, with gentle automatic makeup so it fades in rather "
        "than grabbing.",
    .references = "D. Giannoulis, M. Massberg and J. D. Reiss, \"Digital Dynamic Range "
        "Compressor Design—A Tutorial and Analysis\", J. Audio Eng. Soc. 60(6), 2012.",
    .num_inputs = 2,
    .num_outputs = 1,
    .inputs = k_inputs,
    .num_params = BK_COMPRESSOR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_compressor),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .meter = g_meter,
};
