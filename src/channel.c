/*
 * bk_channel — see include/bekkr/channel.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <string.h>

#include "internal.h"
#include "bekkr/channel.h"

#define SMOOTH_SECONDS 0.005   /* one-pole time constant of every gain */

static const char *const k_sources[] = { "Stereo", "Mono" };
static const char *const k_meters[] = { "Off", "Post-fader", "Post- and pre-fader" };

static const bk_param_info k_params[BK_CHANNEL_NUM_PARAMS] = {
    { "trim", "Trim", "dB",
      "Input gain before everything else: match a quiet or hot source to the "
      "others so faders sit near 0 dB.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 12.0f, 0.0f, 0, NULL },
    { "polarity", "Polarity", "",
      "Inverts the signal, to fix a source that cancels against another.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "pan", "Pan", "",
      "Mono source: place in the stereo field, constant power (-1 left, 1 "
      "right). Stereo source: balance, fading the far side.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 0.0f, 0, NULL },
    { "level", "Level", "dB",
      "The fader. 0 dB passes the signal unchanged; the bottom, -80 dB, is "
      "silence.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -80.0f, 6.0f, 0.0f, 0, NULL },
    { "mute", "Mute", "",
      "Silences the channel, sends included, with a short fade.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "solo_mute", "Solo Mute", "",
      "A second mute for a mixer's solo logic: set when another channel is "
      "soloed. Hosts normally leave it to the mixer.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "source", "Source", "",
      "Stereo uses both inputs and pans as a balance; mono uses the left input "
      "and pans it with constant power.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_sources },
    { "meter", "Metering", "",
      "Which level meters run: none, post-fader, or post- and pre-fader (to see "
      "the level going into the fader, for gain staging).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 2.0f, 3, k_meters },
    { "meter_fall", "Meter Fall", "dB/s",
      "How fast the peak needle falls back.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 200.0f, 20.0f, 0, NULL },
    { "meter_hold", "Meter Hold", "s",
      "How long the peak hold marker stays up.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 10.0f, 1.5f, 0, NULL },
    { "meter_window", "Meter RMS Window", "s",
      "Averaging time of the RMS reading (0.3 reads like a VU meter).",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 3.0f, 0.3f, 0, NULL },
    { "meter_clip", "Meter Clip Level", "dBFS",
      "Samples at or over this level count as clips.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -20.0f, 6.0f, 0.0f, 0, NULL },
};

static void apply_ballistics(bk_channel *c) {
    bk_level_ballistics b = { c->params[BK_CHANNEL_METER_FALL], c->params[BK_CHANNEL_METER_HOLD],
                              c->params[BK_CHANNEL_METER_WINDOW], c->params[BK_CHANNEL_METER_CLIP] };
    bk_level_meter_set_ballistics(&c->post_meter, &b);
    bk_level_meter_set_ballistics(&c->pre_meter, &b);
}

bk_level_meter *bk_channel_level_meter(bk_channel *c, int pre) {
    return pre ? &c->pre_meter : &c->post_meter;
}

static const bk_port_info k_inputs[2] = {
    { "in_left", "In L", "", "Left input, or the mono input.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "in_right", "In R", "", "Right input (stereo source only).", BK_PORT_AUDIO, -1.0f, 1.0f },
};

static const bk_port_info k_outputs[4] = {
    { "out_left", "Out L", "", "Post-fader left: to the bus.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "out_right", "Out R", "", "Post-fader right.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "pre_left", "Pre L", "", "Pre-fader left (after pan and mute): for pre-fader sends.",
      BK_PORT_AUDIO, -1.0f, 1.0f },
    { "pre_right", "Pre R", "", "Pre-fader right.", BK_PORT_AUDIO, -1.0f, 1.0f },
};

static float db_gain(float db) {
    return db <= BK_CHANNEL_SILENT_DB ? 0.0f : powf(10.0f, db / 20.0f);
}

static void update_targets(bk_channel *c) {
    const float *p = c->params;
    float g = db_gain(p[BK_CHANNEL_TRIM]);
    if (p[BK_CHANNEL_POLARITY] >= 0.5f) g = -g;
    if (p[BK_CHANNEL_MUTE] >= 0.5f || p[BK_CHANNEL_SOLO_MUTE] >= 0.5f) g = 0.0f;
    float pan = p[BK_CHANNEL_PAN], l, r;
    if ((int)p[BK_CHANNEL_SOURCE] == BK_CHANNEL_MONO) {
        float a = (pan + 1.0f) * 0.25f * (float)BK_TWO_PI * 0.5f;   /* 0 .. pi/2 */
        l = cosf(a);
        r = sinf(a);
    } else {
        l = pan > 0.0f ? 1.0f - pan : 1.0f;
        r = pan < 0.0f ? 1.0f + pan : 1.0f;
    }
    c->pre_target[0] = g * l;
    c->pre_target[1] = g * r;
    c->post_target = db_gain(p[BK_CHANNEL_LEVEL]);
}

bk_status bk_channel_init(bk_channel *c, float sample_rate) {
    if (!c || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    for (int i = 0; i < BK_CHANNEL_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    c->coef = (float)(1.0 - exp(-1.0 / (SMOOTH_SECONDS * sample_rate)));
    bk_level_meter_init(&c->post_meter, sample_rate);
    bk_level_meter_init(&c->pre_meter, sample_rate);
    apply_ballistics(c);
    update_targets(c);
    bk_channel_reset(c);
    return BK_OK;
}

/* Gains jump to their targets: nothing is playing to click. */
void bk_channel_reset(bk_channel *c) {
    c->pre[0] = c->pre_target[0];
    c->pre[1] = c->pre_target[1];
    c->post = c->post_target;
    bk_level_meter_clear(&c->post_meter);
    bk_level_meter_clear(&c->pre_meter);
}

void bk_channel_set_param(bk_channel *c, int param, float value) {
    if (param < 0 || param >= BK_CHANNEL_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    if (param >= BK_CHANNEL_METER_FALL) apply_ballistics(c);
    else update_targets(c);
}

float bk_channel_get_param(const bk_channel *c, int param) {
    if (param < 0 || param >= BK_CHANNEL_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

static void mix(bk_channel *c, const float *in_l, const float *in_r,
                float *post_l, float *post_r, float *pre_l, float *pre_r, int frames) {
    const int mono = (int)c->params[BK_CHANNEL_SOURCE] == BK_CHANNEL_MONO || !in_r;
    const float k = c->coef;
    float gl = c->pre[0], gr = c->pre[1], gp = c->post;
    const float tl = c->pre_target[0], tr = c->pre_target[1], tp = c->post_target;
    if (gl == tl && gr == tr && gp == tp) {      /* settled: plain gains */
        const float ql = gl * gp, qr = gr * gp;
        for (int i = 0; i < frames; i++) {
            float xl = in_l[i], xr = mono ? xl : in_r[i];
            if (pre_l) pre_l[i] = xl * gl;
            if (pre_r) pre_r[i] = xr * gr;
            post_l[i] = xl * ql;
            if (post_r) post_r[i] = xr * qr;
        }
        return;
    }
    for (int i = 0; i < frames; i++) {
        gl += k * (tl - gl);
        gr += k * (tr - gr);
        gp += k * (tp - gp);
        /* land exactly once inaudibly close (-120 dB) */
        if (fabsf(gl - tl) < 1e-6f) gl = tl;
        if (fabsf(gr - tr) < 1e-6f) gr = tr;
        if (fabsf(gp - tp) < 1e-6f) gp = tp;
        float xl = in_l[i], xr = mono ? xl : in_r[i];
        float l = xl * gl, r = xr * gr;
        if (pre_l) pre_l[i] = l;
        if (pre_r) pre_r[i] = r;
        post_l[i] = l * gp;
        if (post_r) post_r[i] = r * gp;
    }
    c->pre[0] = gl; c->pre[1] = gr; c->post = gp;
}

void bk_channel_process(bk_channel *c, const float *in_l, const float *in_r,
                        float *post_l, float *post_r, float *pre_l, float *pre_r,
                        int frames) {
    mix(c, in_l, in_r, post_l, post_r, pre_l, pre_r, frames);
    int meter = (int)c->params[BK_CHANNEL_METER];
    if (meter >= BK_CHANNEL_METER_POST) bk_level_meter_process(&c->post_meter, post_l, post_r, frames);
    if (meter == BK_CHANNEL_METER_POST_PRE && pre_l)
        bk_level_meter_process(&c->pre_meter, pre_l, pre_r, frames);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls; (void)mem; (void)size;
    return bk_channel_init((bk_channel *)u, sr);
}
static void  g_reset(void *u) { bk_channel_reset((bk_channel *)u); }
static void  g_set(void *u, int p, float v) { bk_channel_set_param((bk_channel *)u, p, v); }
static float g_get(const void *u, int p) { return bk_channel_get_param((const bk_channel *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_channel_process((bk_channel *)u, in[0], in[1], out[0], out[1], out[2], out[3], n);
}

/* Meter 0 is post-fader, 1 pre-fader. */
static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index < 0 || index > 1) return NULL;
    *kind = BK_METER_LEVEL;
    return bk_channel_level_meter((bk_channel *)u, index);
}

const bk_unit_class bk_channel_class = {
    .id = "channel",
    .name = "Channel Strip",
    .category = "utility",
    .description = "A mixer channel: trim, polarity, pan (constant power for mono, "
        "balance for stereo), a dB fader and mute, all smoothed so they never "
        "click, with post-fader outputs for the bus and pre-fader outputs for "
        "sends.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 4,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_CHANNEL_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_channel),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .meter = g_meter,
};
