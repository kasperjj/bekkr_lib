/*
 * bk_glue_compressor — see include/bekkr/glue_compressor.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (default in brackets):
 *   threshold  -30 + p·0.3 dB       [67 → -9.9 dB]
 *   ratio      1.5 + p·0.085        [20 → 3.2]
 *   speed, mix p/100                [30, 100]
 */
#include <string.h>

#include "dynamics_common.h"
#include "bekkr/glue_compressor.h"

#define KNEE_DB  6.0
#define SC_HP_HZ 80.0

static const char *const k_sidechain[2] = { "Self", "Key" };

static const bk_param_info k_params[BK_GLUE_COMPRESSOR_NUM_PARAMS] = {
    { "threshold", "Threshold", "dB",
      "Level where it starts working. At 0 it barely engages; lower "
      "values pull more of the mix into the squeeze.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -30.0f, 0.0f, -9.9f, 0, NULL },
    { "ratio", "Ratio", "",
      "How hard it compresses: 1.5 is gentle cohesion, 10 is an obvious "
      "squash.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 1.5f, 10.0f, 3.2f, 0, NULL },
    { "speed", "Speed", "",
      "Attack and release together: 0 is slow and blooming (30 ms / "
      "1.5 s), 1 is fast and pinching (0.5 ms / 50 ms). Most of the "
      "musical range sits in the lower half.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Parallel blend: 0 is dry, 1 fully compressed. In between keeps the "
      "transients while adding weight.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "sidechain", "Sidechain", "",
      "What the detector listens to: the mix itself, or the key inputs (e.g. "
      "a kick or a voice-over pushing the bus down).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_sidechain },
};

static void update_derived(bk_glue_compressor *g, int param) {
    const int all = param < 0;
    if (all || param == BK_GLUE_COMPRESSOR_SPEED)
        bk_dyn_speed_coeffs(g->params[BK_GLUE_COMPRESSOR_SPEED], g->sample_rate,
                            &g->atk_coef, &g->rel_coef);
    if (all || param == BK_GLUE_COMPRESSOR_THRESHOLD || param == BK_GLUE_COMPRESSOR_RATIO) {
        double thr_db = g->params[BK_GLUE_COMPRESSOR_THRESHOLD];
        double ratio = g->params[BK_GLUE_COMPRESSOR_RATIO];
        /* Static makeup: 40% of the reduction a full-scale signal would see. */
        g->makeup = pow(10.0, 0.4 * (-thr_db) * (1.0 - 1.0 / ratio) / 20.0);
    }
}

bk_status bk_glue_compressor_init(bk_glue_compressor *g, float sample_rate) {
    if (!g || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(g, 0, sizeof(*g));
    g->sample_rate = sample_rate;
    g->sc_alpha = exp(-BK_TWO_PI * SC_HP_HZ / sample_rate);
    for (int i = 0; i < BK_GLUE_COMPRESSOR_NUM_PARAMS; i++) g->params[i] = k_params[i].def;
    update_derived(g, -1);
    bk_gr_meter_init(&g->gr_meter, sample_rate);
    return BK_OK;
}

void bk_glue_compressor_reset(bk_glue_compressor *g) {
    bk_gr_meter_clear(&g->gr_meter);
    g->env = 0.0;
    g->sc_hp_l = g->sc_hp_r = g->sc_x_l = g->sc_x_r = 0.0;
    g->gr_db = 0.0;
}

void bk_glue_compressor_set_param(bk_glue_compressor *g, int param, float value) {
    if (param < 0 || param >= BK_GLUE_COMPRESSOR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == g->params[param]) return;
    g->params[param] = v;
    update_derived(g, param);
}

float bk_glue_compressor_get_param(const bk_glue_compressor *g, int param) {
    if (param < 0 || param >= BK_GLUE_COMPRESSOR_NUM_PARAMS) return 0.0f;
    return g->params[param];
}

float bk_glue_compressor_get_gain_reduction_db(const bk_glue_compressor *g) {
    return (float)g->gr_db;
}

void bk_glue_compressor_tick(bk_glue_compressor *g, float *l, float *r) {
    bk_glue_compressor_tick_key(g, l, r, *l, *r);
}

void bk_glue_compressor_tick_key(bk_glue_compressor *g, float *l, float *r,
                                 float key_l, float key_r) {
    double dry_l = (double)*l;
    double dry_r = (double)*r;
    double det_l = dry_l, det_r = dry_r;
    if (g->params[BK_GLUE_COMPRESSOR_SIDECHAIN] >= 0.5f) {
        det_l = key_l == key_l ? (double)key_l : 0.0;
        det_r = key_r == key_r ? (double)key_r : 0.0;
    }

    /* Detector highpass: y[n] = α(y[n-1] + x[n] - x[n-1]). */
    double sc_l = g->sc_alpha * (g->sc_hp_l + det_l - g->sc_x_l);
    double sc_r = g->sc_alpha * (g->sc_hp_r + det_r - g->sc_x_r);
    g->sc_x_l = det_l;
    g->sc_x_r = det_r;
    g->sc_hp_l = sc_l;
    g->sc_hp_r = sc_r;

    /* Stereo-linked peak, smoothed. */
    double peak = fabs(sc_l);
    if (fabs(sc_r) > peak) peak = fabs(sc_r);
    double coeff = (peak > g->env) ? g->atk_coef : g->rel_coef;
    g->env += coeff * (peak - g->env);
    double env = g->env < 1e-6 ? 1e-6 : g->env;

    double gr_db = bk_dyn_knee_gr_db(20.0 * log10(env),
                                     (double)g->params[BK_GLUE_COMPRESSOR_THRESHOLD],
                                     (double)g->params[BK_GLUE_COMPRESSOR_RATIO], KNEE_DB);
    g->gr_db = gr_db;
    bk_gr_meter_tick_db(&g->gr_meter, (float)gr_db);
    double gain = pow(10.0, -gr_db / 20.0);
    double wet_l = dry_l * gain;
    double wet_r = dry_r * gain;

    /* Saturation that leans in with gain reduction; the small bias adds
     * even harmonics. Normalized to unity small-signal gain. */
    double sat = 0.05 + gr_db * 0.04;
    if (sat > 0.6) sat = 0.6;
    double drive = 1.0 + sat;
    double bias = 0.03 * sat;
    double tb = tanh(bias);
    double inorm = 1.0 / (drive * (1.0 - tb * tb));
    double sat_l = (tanh(wet_l * drive + bias) - tb) * inorm * g->makeup;
    double sat_r = (tanh(wet_r * drive + bias) - tb) * inorm * g->makeup;

    double mix = g->params[BK_GLUE_COMPRESSOR_MIX];
    *l = (float)(dry_l * (1.0 - mix) + sat_l * mix);
    *r = (float)(dry_r * (1.0 - mix) + sat_r * mix);
}

void bk_glue_compressor_process(bk_glue_compressor *g, const float *in_l, const float *in_r,
                                float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_glue_compressor_tick(g, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

void bk_glue_compressor_process_key(bk_glue_compressor *g, const float *in_l, const float *in_r,
                                    const float *key_l, const float *key_r,
                                    float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_glue_compressor_tick_key(g, &l, &r, key_l ? key_l[i] : l, key_r ? key_r[i] : r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_glue_compressor_init((bk_glue_compressor *)u, sr);
}
static void  g_reset(void *u) { bk_glue_compressor_reset((bk_glue_compressor *)u); }
static void  g_set(void *u, int p, float v) {
    bk_glue_compressor_set_param((bk_glue_compressor *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_glue_compressor_get_param((const bk_glue_compressor *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_glue_compressor_process_key((bk_glue_compressor *)u, in[0], in[1], in[2], in[3],
                                   out[0], out[1], n);
}

static const bk_port_info k_inputs[4] = {
    { "in_left", "In L", "", "Left input.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "in_right", "In R", "", "Right input.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "key_left", "Key L", "", "Sidechain left: heard by the detector when sidechain is key.",
      BK_PORT_KEY, -1.0f, 1.0f },
    { "key_right", "Key R", "", "Sidechain right.", BK_PORT_KEY, -1.0f, 1.0f },
};

static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index != 0) return NULL;
    *kind = BK_METER_GAIN_REDUCTION;
    return &((bk_glue_compressor *)u)->gr_meter;
}

const bk_unit_class bk_glue_compressor_class = {
    .id = "glue_compressor",
    .name = "Glue Compressor",
    .category = "dynamics",
    .description = "Stereo bus compressor that makes a mix sound like one thing: bass-free "
        "detector, one speed knob from slow bloom to fast pinch, parallel mix, and a "
        "touch of warmth when pushed.",
    .references = "D. Giannoulis, M. Massberg and J. D. Reiss, \"Digital Dynamic Range "
        "Compressor Design—A Tutorial and Analysis\", J. Audio Eng. Soc. 60(6), 2012.",
    .num_inputs = 4,
    .num_outputs = 2,
    .inputs = k_inputs,
    .num_params = BK_GLUE_COMPRESSOR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_glue_compressor),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .meter = g_meter,
};
