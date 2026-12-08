/*
 * bk_maximizer — see include/bekkr/maximizer.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (default in brackets):
 *   drive    p·0.18 dB              [0]
 *   ceiling  -3 + p·0.03 dB         [50 → -1.5 dB]
 *   release  10 + p·4.9 ms          [50 → 255 ms]
 * The original also had a `target` loudness control that only drew a
 * reference line on its meter; it is dropped (compare
 * bk_maximizer_get_loudness() with your own target instead).
 *
 * The lookahead is 256 samples at 44.1 kHz, rescaled with sample rate.
 * The original hardcoded the K-weighting coefficients from the
 * standard's 48 kHz table and used them at 44.1 kHz, which shifted the
 * meter's filters by ~9%; here they are computed for the actual rate.
 * This only affects the meter, never the audio.
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/maximizer.h"

#define LOOKAHEAD_REF 256
#define LUFS_TAU_S    3.0

static const bk_param_info k_params[BK_MAXIMIZER_NUM_PARAMS] = {
    { "drive", "Drive", "dB",
      "Gain into the limiter. More drive means louder output with the "
      "same peak level, at the cost of dynamics.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 18.0f, 0.0f, 0, NULL },
    { "ceiling", "Ceiling", "dB",
      "Highest level the output may reach, including inter-sample peaks. "
      "-1 dB is a safe choice for lossy encoding.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -3.0f, 0.0f, -1.5f, 0, NULL },
    { "release", "Release", "s",
      "How quickly the level recovers after a peak. Short is louder but "
      "can distort bass; long is smoother but pumps less transparently.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 0.5f, 0.255f, 0, NULL },
};

/* BS.1770 K-weighting at `sr`: a +4 dB high shelf around 1.68 kHz and a
 * ~38 Hz second-order highpass (the standard's analogue prototypes,
 * bilinear-transformed). */
static void kweight_coeffs(bk_maximizer *m, double sr) {
    double f0 = 1681.974450955533, g = 3.999843853973347, q = 0.7071752369554196;
    double k = tan(BK_PI * f0 / sr);
    double vh = pow(10.0, g / 20.0);
    double vb = pow(vh, 0.4996667741545416);
    double a0 = 1.0 + k / q + k * k;
    m->kw_pre_c[DSP_BQ_B0] = (vh + vb * k / q + k * k) / a0;
    m->kw_pre_c[DSP_BQ_B1] = 2.0 * (k * k - vh) / a0;
    m->kw_pre_c[DSP_BQ_B2] = (vh - vb * k / q + k * k) / a0;
    m->kw_pre_c[DSP_BQ_A1] = 2.0 * (k * k - 1.0) / a0;
    m->kw_pre_c[DSP_BQ_A2] = (1.0 - k / q + k * k) / a0;

    f0 = 38.13547087602444;
    q = 0.5003270373238773;
    k = tan(BK_PI * f0 / sr);
    a0 = 1.0 + k / q + k * k;
    m->kw_rlb_c[DSP_BQ_B0] = 1.0;   /* unnormalized numerator, as in the standard */
    m->kw_rlb_c[DSP_BQ_B1] = -2.0;
    m->kw_rlb_c[DSP_BQ_B2] = 1.0;
    m->kw_rlb_c[DSP_BQ_A1] = 2.0 * (k * k - 1.0) / a0;
    m->kw_rlb_c[DSP_BQ_A2] = (1.0 - k / q + k * k) / a0;
}

size_t bk_maximizer_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t line = bk_align16((size_t)bk_scale_len(LOOKAHEAD_REF, sample_rate) * sizeof(float));
    return 3 * line;
}

static void update_derived(bk_maximizer *m, int param) {
    const int all = param < 0;
    if (all || param == BK_MAXIMIZER_DRIVE)
        m->drive_lin = pow(10.0, (double)m->params[BK_MAXIMIZER_DRIVE] / 20.0);
    if (all || param == BK_MAXIMIZER_CEILING)
        m->ceiling_lin = pow(10.0, (double)m->params[BK_MAXIMIZER_CEILING] / 20.0);
    if (all || param == BK_MAXIMIZER_RELEASE)
        m->rel_coef = bk_onepole_tau((double)m->params[BK_MAXIMIZER_RELEASE], m->sample_rate);
}

bk_status bk_maximizer_init(bk_maximizer *m, float sample_rate, void *memory,
                            size_t memory_size) {
    if (!m || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_maximizer_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(m, 0, sizeof(*m));
    m->sample_rate = sample_rate;
    m->lookahead = bk_scale_len(LOOKAHEAD_REF, sample_rate);

    bk_arena arena = { (unsigned char *)memory, memory_size };
    size_t bytes = (size_t)m->lookahead * sizeof(float);
    m->buf_l = (float *)bk_arena_take(&arena, bytes);
    m->buf_r = (float *)bk_arena_take(&arena, bytes);
    m->gain_targets = (float *)bk_arena_take(&arena, bytes);

    m->attack_step = 6.0 / (double)m->lookahead;
    m->lufs_coef = bk_onepole_tau(LUFS_TAU_S, sample_rate);
    kweight_coeffs(m, sample_rate);

    for (int i = 0; i < BK_MAXIMIZER_NUM_PARAMS; i++) m->params[i] = k_params[i].def;
    update_derived(m, -1);
    bk_maximizer_reset(m);
    return BK_OK;
}

void bk_maximizer_reset(bk_maximizer *m) {
    for (int i = 0; i < m->lookahead; i++) {
        m->buf_l[i] = 0.0f;
        m->buf_r[i] = 0.0f;
        m->gain_targets[i] = 1.0f;
    }
    m->pos = 0;
    m->current_gain = 1.0;
    memset(m->tp_x, 0, sizeof(m->tp_x));
    memset(m->kw_pre, 0, sizeof(m->kw_pre));
    memset(m->kw_rlb, 0, sizeof(m->kw_rlb));
    m->lufs_ms = 0.0;
}

void bk_maximizer_set_param(bk_maximizer *m, int param, float value) {
    if (param < 0 || param >= BK_MAXIMIZER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == m->params[param]) return;
    m->params[param] = v;
    update_derived(m, param);
}

float bk_maximizer_get_param(const bk_maximizer *m, int param) {
    if (param < 0 || param >= BK_MAXIMIZER_NUM_PARAMS) return 0.0f;
    return m->params[param];
}

float bk_maximizer_get_loudness(const bk_maximizer *m) {
    double ms = m->lufs_ms < 1e-12 ? 1e-12 : m->lufs_ms;
    return (float)(-0.691 + 10.0 * log10(ms));
}

float bk_maximizer_get_gain_reduction_db(const bk_maximizer *m) {
    return m->current_gain < 1.0 ? (float)(-20.0 * log10(m->current_gain)) : 0.0f;
}

int bk_maximizer_get_latency(const bk_maximizer *m) { return m->lookahead; }

void bk_maximizer_tick(bk_maximizer *m, float *l, float *r) {
    const double ceiling = m->ceiling_lin;
    double in_l = (double)*l * m->drive_lin;
    double in_r = (double)*r * m->drive_lin;

    /* Loudness meter: K-weighted mean square of L + R. */
    double kw[2];
    double ins[2] = { in_l, in_r };
    for (int ch = 0; ch < 2; ch++) {
        double x = dsp_biquad_tick(m->kw_pre_c, m->kw_pre[ch], ins[ch]);
        kw[ch] = dsp_biquad_tick(m->kw_rlb_c, m->kw_rlb[ch], x);
    }
    m->lufs_ms += m->lufs_coef * (kw[0] * kw[0] + kw[1] * kw[1] - m->lufs_ms);

    /* Required gain for this sample, including a midpoint estimate of
     * the inter-sample peak between the previous two samples. The one
     * sample of detection lag is absorbed by the lookahead. */
    double abs_max = fabs(in_l) > fabs(in_r) ? fabs(in_l) : fabs(in_r);
    for (int ch = 0; ch < 2; ch++) {
        double *h = m->tp_x[ch];
        double mid = (-h[2] + 9.0 * h[1] + 9.0 * h[0] - ins[ch]) / 16.0;
        h[2] = h[1]; h[1] = h[0]; h[0] = ins[ch];
        if (fabs(mid) > abs_max) abs_max = fabs(mid);
    }
    double required = (abs_max > ceiling) ? (ceiling / abs_max) : 1.0;

    /* Read the oldest sample, then overwrite its slot. */
    int pos = m->pos;
    double out_l = (double)m->buf_l[pos];
    double out_r = (double)m->buf_r[pos];
    m->buf_l[pos] = (float)in_l;
    m->buf_r[pos] = (float)in_r;
    m->gain_targets[pos] = (float)required;

    double min_target = 1.0;
    for (int i = 0; i < m->lookahead; i++) {
        double g = (double)m->gain_targets[i];
        if (g < min_target) min_target = g;
    }

    /* Down: exponential, steep enough to arrive within the window
     * (residual e^-6). Up: release one-pole. */
    double cg = m->current_gain;
    if (min_target < cg) {
        cg += (min_target - cg) * m->attack_step;
        if (cg < min_target) cg = min_target;
    } else {
        cg += (1.0 - cg) * m->rel_coef;
        if (cg > 1.0) cg = 1.0;
    }
    m->current_gain = cg;

    out_l *= cg;
    out_r *= cg;
    if (++m->pos >= m->lookahead) m->pos = 0;

    /* Hard ceiling for whatever the ramp leaves over. */
    if (out_l >  ceiling) out_l =  ceiling;
    if (out_l < -ceiling) out_l = -ceiling;
    if (out_r >  ceiling) out_r =  ceiling;
    if (out_r < -ceiling) out_r = -ceiling;
    *l = (float)out_l;
    *r = (float)out_r;
}

void bk_maximizer_process(bk_maximizer *m, const float *in_l, const float *in_r,
                          float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_maximizer_tick(m, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_maximizer_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_maximizer_init((bk_maximizer *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_maximizer_reset((bk_maximizer *)u); }
static void  g_set(void *u, int p, float v) { bk_maximizer_set_param((bk_maximizer *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_maximizer_get_param((const bk_maximizer *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_maximizer_process((bk_maximizer *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_maximizer_class = {
    .id = "maximizer",
    .name = "Maximizer",
    .category = "dynamics",
    .description = "Brick-wall lookahead limiter for the end of the master bus: drive for "
        "loudness, a ceiling that holds between samples too, and a built-in "
        "short-term loudness meter.",
    .references = "ITU-R Recommendation BS.1770-4, \"Algorithms to measure audio programme "
        "loudness and true-peak audio level\", 2015.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_MAXIMIZER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_maximizer),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
