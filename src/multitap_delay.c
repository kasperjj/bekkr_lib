/*
 * bk_multitap_delay — see include/bekkr/multitap_delay.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Decoupling: the original picked each tap time from 14 beat divisions
 * (1/32 .. 1/1) at the global tempo. Times are now plain seconds; the
 * defaults are the original divisions at 120 BPM. Pan −100..100 and
 * filter −100..100 map to −1..1; the filter's original dead zone
 * (|value| ≤ 3 → bypass) becomes |value| < 0.035. Feedback and mix
 * 0..100 map to 0..1.
 *
 * Quirk kept: a tap filter in its dead zone stops updating, so its
 * state is stale when it is switched back on.
 */
#include <string.h>

#include "dsp_delay.h"
#include "dsp_filter.h"
#include "bekkr/multitap_delay.h"

#define FILTER_DEADZONE 0.035f

static const bk_param_info k_params[BK_MULTITAP_DELAY_NUM_PARAMS] = {
#define TAP_PARAMS(n, time_def, pan_def, filt_def)                                    \
    { "time" #n, "Time " #n, "s",                                                     \
      "Delay of echo " #n ". Changes glide like tape. Use "                           \
      "bk_beats_to_seconds() to lock it to a tempo.",                                 \
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.001f, 5.0f, time_def, 0, NULL },                \
    { "pan" #n, "Pan " #n, "",                                                        \
      "Stereo position of echo " #n ": -1 left, 0 center, 1 right.",                  \
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, pan_def, 0, NULL },               \
    { "filter" #n, "Filter " #n, "",                                                  \
      "Tone of echo " #n ". Negative values darken it with a lowpass "                \
      "(sounds farther away), positive values thin it with a highpass, "             \
      "0 leaves it untouched. Resonance rises toward the extremes.",                  \
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, filt_def, 0, NULL }
    TAP_PARAMS(1, 0.16666667f, -0.5f, 0.0f),
    TAP_PARAMS(2, 0.5f, 0.5f, -0.3f),
    TAP_PARAMS(3, 1.0f, 0.0f, -0.6f),
#undef TAP_PARAMS
    { "feedback", "Feedback", "",
      "How much of the echo pattern comes back to repeat, a little "
      "darker each pass.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.35f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is echoes only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

/* Recompute tap `i`'s derived values for its param `which` (0 time,
 * 1 pan, 2 filter), or all of them when `which` < 0. */
static void update_tap(bk_multitap_delay *d, int i, int which) {
    bk_multitap_delay_tap *t = &d->taps[i];
    const float *p = &d->params[i * 3];
    const double sr = d->sample_rate;

    if (which < 0 || which == 0) {
        double len = (double)p[0] * sr;
        double max_len = (double)(d->buf_len - 2);
        t->target_len = len > max_len ? max_len : len;
    }

    if (which < 0 || which == 1) {
        double angle = ((double)p[1] + 1.0) * BK_PI * 0.25;   /* 0 .. π/2 */
        t->gain_l = cos(angle);
        t->gain_r = sin(angle);
    }

    if (which >= 0 && which != 2) return;
    float filt = p[2];
    t->filter_on = (filt <= -FILTER_DEADZONE || filt >= FILTER_DEADZONE);
    if (!t->filter_on) return;
    t->is_lowpass = filt < 0.0f;
    double amt = fabs((double)filt);
    double q = 0.7 + amt * (2.0 - 0.7);
    double cutoff = t->is_lowpass ? 20000.0 * pow(50.0 / 20000.0, amt)
                                  : 50.0 * pow(20000.0 / 50.0, amt);
    dsp_svf_make(t->svf, dsp_svf_g(cutoff, sr, 0.49), 1.0 / q);
}

static void update_derived(bk_multitap_delay *d) {
    for (int i = 0; i < 3; i++) update_tap(d, i, -1);
    /* Capped below 1 so the loop stays stable whatever the filters do. */
    d->feedback = (double)d->params[BK_MULTITAP_DELAY_FEEDBACK] * 0.85;
}

size_t bk_multitap_delay_memory_size(float sample_rate, float max_time) {
    if (!(sample_rate > 0.0f) || !(max_time > 0.0f)) return 0;
    size_t n = (size_t)((double)max_time * (double)sample_rate + 0.5) + 3;
    return n * sizeof(float);
}

bk_status bk_multitap_delay_init(bk_multitap_delay *d, float sample_rate, void *memory,
                                 size_t memory_size) {
    if (!d || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    size_t len = memory_size / sizeof(float);
    if (len < 4 || len > 0x7fffffff) return BK_ERR_MEMORY_SIZE;
    memset(d, 0, sizeof(*d));
    d->sample_rate = sample_rate;
    d->buf = (float *)memory;
    d->buf_len = (int)len;
    d->glide_coef = bk_onepole_tau(0.05, sample_rate);
    d->fb_lp_coef = bk_onepole_hz(10000.0, sample_rate);
    for (int i = 0; i < BK_MULTITAP_DELAY_NUM_PARAMS; i++) d->params[i] = k_params[i].def;
    update_derived(d);
    bk_multitap_delay_reset(d);
    return BK_OK;
}

void bk_multitap_delay_reset(bk_multitap_delay *d) {
    memset(d->buf, 0, (size_t)d->buf_len * sizeof(float));
    d->write = 0;
    d->fb_lp = 0.0;
    for (int i = 0; i < 3; i++) {
        d->taps[i].cur_len = 0.0;
        d->taps[i].svf_s[0] = d->taps[i].svf_s[1] = 0.0;
    }
}

void bk_multitap_delay_set_param(bk_multitap_delay *d, int param, float value) {
    if (param < 0 || param >= BK_MULTITAP_DELAY_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == d->params[param]) return;
    d->params[param] = v;
    if (param < 9) update_tap(d, param / 3, param % 3);
    else if (param == BK_MULTITAP_DELAY_FEEDBACK)
        d->feedback = (double)d->params[BK_MULTITAP_DELAY_FEEDBACK] * 0.85;
}

float bk_multitap_delay_get_param(const bk_multitap_delay *d, int param) {
    if (param < 0 || param >= BK_MULTITAP_DELAY_NUM_PARAMS) return 0.0f;
    return d->params[param];
}

float bk_multitap_delay_max_time(const bk_multitap_delay *d) {
    return (float)((double)(d->buf_len - 2) / d->sample_rate);
}

void bk_multitap_delay_tick(bk_multitap_delay *d, float *l, float *r) {
    const int len = d->buf_len;
    double dry_l = *l, dry_r = *r;
    double dry_mono = (dry_l + dry_r) * 0.5;

    double out[3];
    for (int i = 0; i < 3; i++) {
        bk_multitap_delay_tap *t = &d->taps[i];
        /* Glide the delay time; the first sample after reset snaps. */
        if (t->cur_len < 1.0) t->cur_len = t->target_len;
        t->cur_len += d->glide_coef * (t->target_len - t->cur_len);

        double pos = (double)d->write - t->cur_len;
        while (pos < 0.0) pos += (double)len;
        if (pos >= (double)len) pos -= (double)len;
        double v = dsp_ring_lerp(d->buf, len, pos);

        if (t->filter_on) {
            double v1, v2;
            dsp_svf_tick(t->svf, t->svf_s, v, &v1, &v2);
            v = t->is_lowpass ? v2 : (v - t->svf[DSP_SVF_K] * v1 - v2);
        }
        out[i] = v;
    }

    /* Mean of the taps back into the line, through a fixed 10 kHz
     * one-pole so each repeat is a little darker. */
    double mean = (out[0] + out[1] + out[2]) / 3.0;
    d->fb_lp += d->fb_lp_coef * (d->feedback * mean - d->fb_lp);
    d->buf[d->write] = (float)(dry_mono + d->fb_lp);
    if (++d->write >= len) d->write = 0;

    double wet_l = 0.0, wet_r = 0.0;
    for (int i = 0; i < 3; i++) {
        wet_l += out[i] * d->taps[i].gain_l;
        wet_r += out[i] * d->taps[i].gain_r;
    }
    const double inv_sqrt3 = 0.5773502691896258;
    wet_l *= inv_sqrt3;
    wet_r *= inv_sqrt3;

    double mix = d->params[BK_MULTITAP_DELAY_MIX];
    *l = (float)(dry_l * (1.0 - mix) + wet_l * mix);
    *r = (float)(dry_r * (1.0 - mix) + wet_r * mix);
}

void bk_multitap_delay_process(bk_multitap_delay *d, const float *in_l, const float *in_r,
                               float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_multitap_delay_tick(d, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) {
    (void)cls;
    return bk_multitap_delay_memory_size(sr, BK_MULTITAP_DELAY_GENERIC_MAX_TIME);
}
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_multitap_delay_init((bk_multitap_delay *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_multitap_delay_reset((bk_multitap_delay *)u); }
static void  g_set(void *u, int p, float v) {
    bk_multitap_delay_set_param((bk_multitap_delay *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_multitap_delay_get_param((const bk_multitap_delay *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_multitap_delay_process((bk_multitap_delay *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_multitap_delay_class = {
    .id = "multitap_delay",
    .name = "Multi-Tap Delay",
    .category = "delay",
    .description = "Three echoes, each with its own time, pan and lowpass/highpass "
        "tone, repeating as a pattern with feedback. Builds rhythmic depth across "
        "the stereo field.",
    .references = "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_MULTITAP_DELAY_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_multitap_delay),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
