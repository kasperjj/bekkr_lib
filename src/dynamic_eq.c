/*
 * bk_dynamic_eq — see include/bekkr/dynamic_eq.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (default in brackets):
 *   frequency  50·300^(p/100) Hz    [60 → 1532 Hz]
 *   q          0.3 + p·0.057        [40 → 2.58]
 *   threshold  -30 + p·0.3 dB       [75 → -7.5 dB]
 *   ratio      1.5 + p·0.085        [30 → 4.05]
 *   speed      p/100                [60]
 * The frequency is additionally limited to 0.45·sample rate so the
 * filters stay valid at low rates (no effect at 44.1 kHz and up).
 */
#include <string.h>

#include "dynamics_common.h"
#include "dsp_filter.h"
#include "bekkr/dynamic_eq.h"

#define KNEE_DB 6.0

static const bk_param_info k_params[BK_DYNAMIC_EQ_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Center of the region to watch and cut: ~6 kHz for sibilance, "
      "200-400 Hz for boom, 2-4 kHz for harshness.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 50.0f, 15000.0f, 1531.9f, 0, NULL },
    { "q", "Q", "",
      "Width of the region: low values are broad and gentle, high values "
      "narrow and surgical.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.3f, 6.0f, 2.58f, 0, NULL },
    { "threshold", "Threshold", "dB",
      "How loud the region may get before the cut kicks in.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -30.0f, 0.0f, -7.5f, 0, NULL },
    { "ratio", "Ratio", "",
      "How deeply the cut digs in once the region is over the threshold.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 1.5f, 10.0f, 4.05f, 0, NULL },
    { "speed", "Speed", "",
      "Attack and release together: 0 is slow and smooth (30 ms / 1.5 s), "
      "1 is fast enough to catch single consonants (0.5 ms / 50 ms).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
};

static void update_derived(bk_dynamic_eq *e, int param) {
    const int all = param < 0;
    double sr = e->sample_rate;
    if (all || param == BK_DYNAMIC_EQ_SPEED)
        bk_dyn_speed_coeffs(e->params[BK_DYNAMIC_EQ_SPEED], sr, &e->atk_coef, &e->rel_coef);

    if (all || param == BK_DYNAMIC_EQ_FREQUENCY || param == BK_DYNAMIC_EQ_Q) {
        double fc = e->params[BK_DYNAMIC_EQ_FREQUENCY];
        if (fc > 0.45 * sr) fc = 0.45 * sr;
        double omega = BK_TWO_PI * fc / sr;
        e->cos_w = cos(omega);
        e->alpha = sin(omega) / (2.0 * (double)e->params[BK_DYNAMIC_EQ_Q]);

        /* Constant 0 dB peak bandpass for the detector. */
        dsp_biquad_design(e->bp, DSP_BQ_BANDPASS, e->cos_w, e->alpha, 1.0);
    }
}

bk_status bk_dynamic_eq_init(bk_dynamic_eq *e, float sample_rate) {
    if (!e || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(e, 0, sizeof(*e));
    e->sample_rate = sample_rate;
    for (int i = 0; i < BK_DYNAMIC_EQ_NUM_PARAMS; i++) e->params[i] = k_params[i].def;
    update_derived(e, -1);
    bk_gr_meter_init(&e->gr_meter, sample_rate);
    return BK_OK;
}

void bk_dynamic_eq_reset(bk_dynamic_eq *e) {
    bk_gr_meter_clear(&e->gr_meter);
    memset(e->bp_state, 0, sizeof(e->bp_state));
    memset(e->pk_state, 0, sizeof(e->pk_state));
    e->env = 0.0;
    e->gr_db = 0.0;
}

void bk_dynamic_eq_set_param(bk_dynamic_eq *e, int param, float value) {
    if (param < 0 || param >= BK_DYNAMIC_EQ_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == e->params[param]) return;
    e->params[param] = v;
    update_derived(e, param);
}

float bk_dynamic_eq_get_param(const bk_dynamic_eq *e, int param) {
    if (param < 0 || param >= BK_DYNAMIC_EQ_NUM_PARAMS) return 0.0f;
    return e->params[param];
}

float bk_dynamic_eq_get_gain_reduction_db(const bk_dynamic_eq *e) {
    return (float)e->gr_db;
}

void bk_dynamic_eq_tick(bk_dynamic_eq *e, float *l, float *r) {
    double in_l = (double)*l, in_r = (double)*r;

    /* Detector: stereo-linked peak of the band-passed signal. */
    double bp_l = dsp_biquad_tick(e->bp, e->bp_state[0], in_l);
    double bp_r = dsp_biquad_tick(e->bp, e->bp_state[1], in_r);
    double peak = fabs(bp_l);
    if (fabs(bp_r) > peak) peak = fabs(bp_r);
    double coeff = (peak > e->env) ? e->atk_coef : e->rel_coef;
    e->env += coeff * (peak - e->env);
    double env = e->env < 1e-6 ? 1e-6 : e->env;

    double gr_db = bk_dyn_knee_gr_db(20.0 * log10(env),
                                     (double)e->params[BK_DYNAMIC_EQ_THRESHOLD],
                                     (double)e->params[BK_DYNAMIC_EQ_RATIO], KNEE_DB);
    e->gr_db = gr_db;
    bk_gr_meter_tick_db(&e->gr_meter, (float)gr_db);

    /* Peaking EQ with gain -gr_db, recomputed per sample so the cut
     * follows the detector without zipper noise. */
    double pk[DSP_BQ_NCOEF];
    dsp_biquad_design(pk, DSP_BQ_PEAK, e->cos_w, e->alpha, pow(10.0, -gr_db / 40.0));

    *l = (float)dsp_biquad_tick(pk, e->pk_state[0], in_l);
    *r = (float)dsp_biquad_tick(pk, e->pk_state[1], in_r);
}

void bk_dynamic_eq_process(bk_dynamic_eq *e, const float *in_l, const float *in_r,
                           float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_dynamic_eq_tick(e, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_dynamic_eq_init((bk_dynamic_eq *)u, sr);
}
static void  g_reset(void *u) { bk_dynamic_eq_reset((bk_dynamic_eq *)u); }
static void  g_set(void *u, int p, float v) { bk_dynamic_eq_set_param((bk_dynamic_eq *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_dynamic_eq_get_param((const bk_dynamic_eq *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_dynamic_eq_process((bk_dynamic_eq *)u, in[0], in[1], out[0], out[1], n);
}

static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index != 0) return NULL;
    *kind = BK_METER_GAIN_REDUCTION;
    return &((bk_dynamic_eq *)u)->gr_meter;
}

const bk_unit_class bk_dynamic_eq_class = {
    .id = "dynamic_eq",
    .name = "Dynamic EQ",
    .category = "dynamics",
    .description = "A stereo EQ cut that only happens while a frequency region is too "
        "loud: de-essing, taming a boomy note, softening harshness without dulling "
        "the whole mix.",
    .references = "R. Bristow-Johnson, \"Cookbook formulae for audio EQ biquad filter "
        "coefficients\". D. Giannoulis, M. Massberg and J. D. Reiss, \"Digital Dynamic "
        "Range Compressor Design—A Tutorial and Analysis\", J. Audio Eng. Soc. 60(6), "
        "2012.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_DYNAMIC_EQ_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_dynamic_eq),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .meter = g_meter,
};
