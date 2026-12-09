/*
 * bk_multiband_compressor — see include/bekkr/multiband_compressor.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (default in brackets):
 *   thresholds  -30 + p·0.3 dB      [70 → -9, 80 → -6, 80 → -6]
 *   ratio       1.5 + p·0.085       [30 → 4.05]
 *   speed       p/100               [40]
 *
 * The high crossover is applied first: splitting at 200 Hz first would
 * leave the low band without the 2 kHz crossover's allpass rotation and
 * the recombined sum would dip in the low mids.
 */
#include <string.h>

#include "dynamics_common.h"
#include "dsp_filter.h"
#include "bekkr/multiband_compressor.h"

#define F_LO    200.0
#define F_HI    2000.0
#define KNEE_DB 6.0

static const bk_param_info k_params[BK_MULTIBAND_COMPRESSOR_NUM_PARAMS] = {
    { "threshold_low", "Low Threshold", "dB",
      "Where the low band (below 200 Hz: kick, bass body) starts "
      "compressing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -30.0f, 0.0f, -9.0f, 0, NULL },
    { "threshold_mid", "Mid Threshold", "dB",
      "Where the mid band (200 Hz to 2 kHz: vocals, instruments) starts "
      "compressing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -30.0f, 0.0f, -6.0f, 0, NULL },
    { "threshold_high", "High Threshold", "dB",
      "Where the high band (above 2 kHz: cymbals, air) starts "
      "compressing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -30.0f, 0.0f, -6.0f, 0, NULL },
    { "ratio", "Ratio", "",
      "How hard every band compresses once over its threshold: 1.5 is "
      "gentle, 10 is a squash.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 1.5f, 10.0f, 4.05f, 0, NULL },
    { "speed", "Speed", "",
      "Attack and release together: 0 is slow and blooming (30 ms / "
      "1.5 s), 1 is fast and tight (0.5 ms / 50 ms).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
};

static void update_derived(bk_multiband_compressor *c) {
    bk_dyn_speed_coeffs(c->params[BK_MULTIBAND_COMPRESSOR_SPEED], c->sample_rate,
                        &c->atk_coef, &c->rel_coef);
}

bk_status bk_multiband_compressor_init(bk_multiband_compressor *c, float sample_rate) {
    if (!c || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    /* Keep the high crossover below Nyquist at very low rates. */
    double f_hi = F_HI < 0.45 * sample_rate ? F_HI : 0.45 * sample_rate;
    dsp_lr4_make(c->xo[0], f_hi, sample_rate);
    dsp_lr4_make(c->xo[1], F_LO, sample_rate);
    for (int i = 0; i < BK_MULTIBAND_COMPRESSOR_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    update_derived(c);
    bk_gr_meter_init(&c->gr_meter, sample_rate);
    return BK_OK;
}

void bk_multiband_compressor_reset(bk_multiband_compressor *c) {
    bk_gr_meter_clear(&c->gr_meter);
    memset(c->xo_state, 0, sizeof(c->xo_state));
    memset(c->env, 0, sizeof(c->env));
    memset(c->gr_db, 0, sizeof(c->gr_db));
}

void bk_multiband_compressor_set_param(bk_multiband_compressor *c, int param, float value) {
    if (param < 0 || param >= BK_MULTIBAND_COMPRESSOR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    update_derived(c);
}

float bk_multiband_compressor_get_param(const bk_multiband_compressor *c, int param) {
    if (param < 0 || param >= BK_MULTIBAND_COMPRESSOR_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

float bk_multiband_compressor_get_gain_reduction_db(const bk_multiband_compressor *c,
                                                    int band) {
    if (band < 0 || band > 2) return 0.0f;
    return (float)c->gr_db[band];
}

void bk_multiband_compressor_tick(bk_multiband_compressor *c, float *l, float *r) {
    double in_l = (double)*l, in_r = (double)*r;

    double lm_l, lm_r, band_l[3], band_r[3];
    dsp_lr4_split(c->xo[0], c->xo_state[0][0], in_l, &lm_l, &band_l[2]);
    dsp_lr4_split(c->xo[0], c->xo_state[0][1], in_r, &lm_r, &band_r[2]);
    dsp_lr4_split(c->xo[1], c->xo_state[1][0], lm_l, &band_l[0], &band_l[1]);
    dsp_lr4_split(c->xo[1], c->xo_state[1][1], lm_r, &band_r[0], &band_r[1]);

    const double ratio = c->params[BK_MULTIBAND_COMPRESSOR_RATIO];
    for (int b = 0; b < 3; b++) {
        double peak = fabs(band_l[b]);
        if (fabs(band_r[b]) > peak) peak = fabs(band_r[b]);
        double coeff = (peak > c->env[b]) ? c->atk_coef : c->rel_coef;
        c->env[b] += coeff * (peak - c->env[b]);
        double env = c->env[b] < 1e-6 ? 1e-6 : c->env[b];
        double gr_db = bk_dyn_knee_gr_db(
            20.0 * log10(env),
            (double)c->params[BK_MULTIBAND_COMPRESSOR_THRESHOLD_LOW + b], ratio, KNEE_DB);
        c->gr_db[b] = gr_db;
        double gain = pow(10.0, -gr_db / 20.0);
        band_l[b] *= gain;
        band_r[b] *= gain;
    }

    {
        double deepest = c->gr_db[0];
        for (int b = 1; b < 3; b++) if (c->gr_db[b] > deepest) deepest = c->gr_db[b];
        bk_gr_meter_tick_db(&c->gr_meter, (float)deepest);
    }
    *l = (float)(band_l[0] + band_l[1] + band_l[2]);
    *r = (float)(band_r[0] + band_r[1] + band_r[2]);
}

void bk_multiband_compressor_process(bk_multiband_compressor *c, const float *in_l,
                                     const float *in_r, float *out_l, float *out_r,
                                     int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_multiband_compressor_tick(c, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_multiband_compressor_init((bk_multiband_compressor *)u, sr);
}
static void  g_reset(void *u) { bk_multiband_compressor_reset((bk_multiband_compressor *)u); }
static void  g_set(void *u, int p, float v) {
    bk_multiband_compressor_set_param((bk_multiband_compressor *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_multiband_compressor_get_param((const bk_multiband_compressor *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_multiband_compressor_process((bk_multiband_compressor *)u, in[0], in[1], out[0],
                                    out[1], n);
}

static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index != 0) return NULL;
    *kind = BK_METER_GAIN_REDUCTION;
    return &((bk_multiband_compressor *)u)->gr_meter;
}

const bk_unit_class bk_multiband_compressor_class = {
    .id = "multiband_compressor",
    .name = "Multiband Compressor",
    .category = "dynamics",
    .description = "Three-band stereo bus compressor split at 200 Hz and 2 kHz, with a "
        "threshold per band and shared ratio and speed, so the low end can pump "
        "without ducking the highs.",
    .references = "S. H. Linkwitz, \"Active Crossover Networks for Noncoincident Drivers\", "
        "J. Audio Eng. Soc. 24(1), 1976. D. Giannoulis, M. Massberg and J. D. Reiss, "
        "\"Digital Dynamic Range Compressor Design—A Tutorial and Analysis\", J. Audio "
        "Eng. Soc. 60(6), 2012.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_MULTIBAND_COMPRESSOR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_multiband_compressor),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .meter = g_meter,
};
