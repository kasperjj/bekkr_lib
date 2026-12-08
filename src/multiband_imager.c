/*
 * bk_multiband_imager — see include/bekkr/multiband_imager.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: width-lo/-mid/-hi 0..100 with 50 = unity
 * → side gain 0..2 (value / 50).
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/multiband_imager.h"

#define F_LO 200.0
#define F_HI 2000.0

static const bk_param_info k_params[BK_MULTIBAND_IMAGER_NUM_PARAMS] = {
    { "width_low", "Low Width", "",
      "Stereo width below 200 Hz: 0 is mono (the usual choice for a "
      "solid bottom end), 1 unchanged, 2 twice as wide.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 2.0f, 1.0f, 0, NULL },
    { "width_mid", "Mid Width", "",
      "Stereo width from 200 Hz to 2 kHz, where vocals and the body of "
      "most instruments sit.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 2.0f, 1.0f, 0, NULL },
    { "width_high", "High Width", "",
      "Stereo width above 2 kHz. Pushing it past 1 opens up the top "
      "without smearing the center.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 2.0f, 1.0f, 0, NULL },
};

bk_status bk_multiband_imager_init(bk_multiband_imager *m, float sample_rate) {
    if (!m || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(m, 0, sizeof(*m));
    m->sample_rate = sample_rate;
    dsp_lr4_make(m->xo[0], F_HI, m->sample_rate);
    dsp_lr4_make(m->xo[1], F_LO, m->sample_rate);
    for (int i = 0; i < BK_MULTIBAND_IMAGER_NUM_PARAMS; i++) m->params[i] = k_params[i].def;
    return BK_OK;
}

void bk_multiband_imager_reset(bk_multiband_imager *m) {
    memset(m->state, 0, sizeof(m->state));
}

void bk_multiband_imager_set_param(bk_multiband_imager *m, int param, float value) {
    if (param < 0 || param >= BK_MULTIBAND_IMAGER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == m->params[param]) return;
    m->params[param] = v;
}

float bk_multiband_imager_get_param(const bk_multiband_imager *m, int param) {
    if (param < 0 || param >= BK_MULTIBAND_IMAGER_NUM_PARAMS) return 0.0f;
    return m->params[param];
}

void bk_multiband_imager_tick(bk_multiband_imager *m, float *l, float *r) {
    double in[2] = { *l, *r };
    double band[3][2];   /* [low, mid, high][channel] */
    /* Split at 2 kHz first, then split the lower part at 200 Hz: the
     * 200 Hz allpass rotation at 2 kHz is then the only phase mismatch. */
    for (int ch = 0; ch < 2; ch++) {
        double lowmid;
        dsp_lr4_split(m->xo[0], m->state[0][ch], in[ch], &lowmid, &band[2][ch]);
        dsp_lr4_split(m->xo[1], m->state[1][ch], lowmid, &band[0][ch], &band[1][ch]);
    }
    double out_l = 0.0, out_r = 0.0;
    for (int b = 0; b < 3; b++) {
        double mid = (band[b][0] + band[b][1]) * 0.5;
        double side = (band[b][0] - band[b][1]) * 0.5 * (double)m->params[b];
        out_l += mid + side;
        out_r += mid - side;
    }
    *l = (float)out_l;
    *r = (float)out_r;
}

void bk_multiband_imager_process(bk_multiband_imager *m, const float *in_l,
                                 const float *in_r, float *out_l, float *out_r,
                                 int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_multiband_imager_tick(m, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_multiband_imager_init((bk_multiband_imager *)u, sr);
}
static void  g_reset(void *u) { bk_multiband_imager_reset((bk_multiband_imager *)u); }
static void  g_set(void *u, int p, float v) {
    bk_multiband_imager_set_param((bk_multiband_imager *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_multiband_imager_get_param((const bk_multiband_imager *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_multiband_imager_process((bk_multiband_imager *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_multiband_imager_class = {
    .id = "multiband_imager",
    .name = "Multiband Imager",
    .category = "stereo",
    .description = "Three-band stereo width with crossovers at 200 Hz and 2 kHz: mono "
        "the lows, keep the mids, widen the highs.",
    .references = "S. H. Linkwitz, \"Active crossover networks for noncoincident "
        "drivers\", J. Audio Eng. Soc. 24(1), 1976. R. Bristow-Johnson, \"Cookbook "
        "formulae for audio EQ biquad filter coefficients\".",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_MULTIBAND_IMAGER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_multiband_imager),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
