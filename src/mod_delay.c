/*
 * bk_mod_delay — see include/bekkr/mod_delay.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The original pushed one value per UI frame into a ring and estimated
 * the tap positions from the BPM assuming 60 frames per second, so tap
 * times drifted with the frame rate. Here the line runs at a fixed
 * ~2 kHz storage rate with exact tap times, a free (seconds) mode and
 * glided time changes. Taps at 1×, 2×, 3× the spacing as before.
 */
#include <string.h>

#include "internal.h"
#include "dsp_tempo.h"
#include "bekkr/mod_delay.h"

#define STORE_RATE 2000.0
#define NUM_SYNC (DSP_NUM_DIVISIONS + 1)

static const char *const k_sync_choices[NUM_SYNC] = {
    "Off", "1/1", "1/2.", "1/2", "1/4.", "1/4T", "1/4", "1/8.", "1/8T", "1/8", "1/16"
};

static const bk_param_info k_params[BK_MOD_DELAY_NUM_PARAMS] = {
    { "time", "Time", "s",
      "Spacing between taps when sync is off: the taps trail the input by "
      "1×, 2× and 3× this time.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.001f, 4.0f, 0.25f, 0, NULL },
    { "sync", "Sync", "",
      "Lock the tap spacing to a beat division at the tempo. Off uses the "
      "time in seconds.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, (float)(NUM_SYNC - 1), 9.0f, NUM_SYNC,
      k_sync_choices },
    { "tempo", "Tempo", "BPM",
      "Tempo for the synced spacing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
};

static const bk_port_info k_inputs[1] = {
    { "in", "In", "", "Control signal to delay. Nominally -1 .. 1; any range passes.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
};
static const bk_port_info k_outputs[BK_MOD_DELAY_NUM_TAPS] = {
    { "tap1", "Tap 1", "", "Input delayed by 1× the spacing.", BK_PORT_CONTROL, -1.0f, 1.0f },
    { "tap2", "Tap 2", "", "Input delayed by 2× the spacing.", BK_PORT_CONTROL, -1.0f, 1.0f },
    { "tap3", "Tap 3", "", "Input delayed by 3× the spacing.", BK_PORT_CONTROL, -1.0f, 1.0f },
};

static int decim_for(double sample_rate) {
    int d = (int)(sample_rate / STORE_RATE + 0.5);
    return d < 1 ? 1 : d;
}

/* Longest tap-3 delay (input samples) the buffer can serve. */
static double max_delay(const bk_mod_delay *d) {
    return (double)(d->len - 4) * d->decim;
}

static void update_derived(bk_mod_delay *d) {
    int sync = (int)d->params[BK_MOD_DELAY_SYNC];
    double spacing = sync == BK_MOD_DELAY_SYNC_OFF
        ? (double)d->params[BK_MOD_DELAY_TIME]
        : dsp_division_beats(sync - 1) * 60.0 / (double)d->params[BK_MOD_DELAY_TEMPO];
    double s = spacing * d->sample_rate;
    double hi = max_delay(d) / BK_MOD_DELAY_NUM_TAPS;
    double lo = 2.0 * d->decim;
    if (s > hi) s = hi;
    if (s < lo) s = lo;
    d->target = s;
}

size_t bk_mod_delay_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    int decim = decim_for(sample_rate);
    double secs = BK_MOD_DELAY_NUM_TAPS * (double)BK_MOD_DELAY_MAX_SPACING;
    size_t n = (size_t)(secs * (double)sample_rate / decim + 0.5) + 8;
    return n * sizeof(float);
}

bk_status bk_mod_delay_init(bk_mod_delay *d, float sample_rate, void *memory, size_t memory_size) {
    if (!d || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    size_t len = memory_size / sizeof(float);
    if (len < 16 || len > 0x7fffffff) return BK_ERR_MEMORY_SIZE;
    memset(d, 0, sizeof(*d));
    d->sample_rate = sample_rate;
    d->decim = decim_for(sample_rate);
    d->buf = (float *)memory;
    d->len = (int)len;
    d->time_coef = bk_onepole_tau(0.05, sample_rate);
    for (int i = 0; i < BK_MOD_DELAY_NUM_PARAMS; i++) d->params[i] = k_params[i].def;
    update_derived(d);
    bk_mod_delay_reset(d);
    return BK_OK;
}

void bk_mod_delay_reset(bk_mod_delay *d) {
    memset(d->buf, 0, (size_t)d->len * sizeof(float));
    d->write = 0;
    d->acc = 0.0;
    d->acc_n = 0;
    d->cur = 0.0;
}

void bk_mod_delay_set_param(bk_mod_delay *d, int param, float value) {
    if (param < 0 || param >= BK_MOD_DELAY_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == d->params[param]) return;
    d->params[param] = v;
    update_derived(d);
}

float bk_mod_delay_get_param(const bk_mod_delay *d, int param) {
    if (param < 0 || param >= BK_MOD_DELAY_NUM_PARAMS) return 0.0f;
    return d->params[param];
}

float bk_mod_delay_max_time(const bk_mod_delay *d) {
    return (float)(max_delay(d) / BK_MOD_DELAY_NUM_TAPS / d->sample_rate);
}

/* Value `delay` input samples ago. Stored sample k averages input
 * samples [k·D, k·D + D − 1], so its centre lies (D − 1)/2 after the
 * block start; read linearly between stored samples. */
static double read_back(const bk_mod_delay *d, double delay) {
    double back = (delay + 0.5 * (d->decim - 1) - d->acc_n) / d->decim;
    double pos = (double)d->write - back;
    while (pos < 0.0) pos += d->len;
    int i0 = (int)pos;
    double f = pos - i0;
    if (i0 >= d->len) i0 -= d->len;
    int i1 = i0 + 1 >= d->len ? 0 : i0 + 1;
    return d->buf[i0] + f * ((double)d->buf[i1] - d->buf[i0]);
}

void bk_mod_delay_tick(bk_mod_delay *d, float in, float out[BK_MOD_DELAY_NUM_TAPS]) {
    if (d->cur <= 0.0) d->cur = d->target;   /* snap after reset */
    d->cur += d->time_coef * (d->target - d->cur);
    for (int t = 0; t < BK_MOD_DELAY_NUM_TAPS; t++)
        out[t] = (float)read_back(d, d->cur * (t + 1));

    d->acc += in == in ? (double)in : 0.0;
    if (++d->acc_n >= d->decim) {
        d->buf[d->write] = (float)(d->acc / d->decim);
        if (++d->write >= d->len) d->write = 0;
        d->acc = 0.0;
        d->acc_n = 0;
    }
}

void bk_mod_delay_process(bk_mod_delay *d, const float *in, float *const *out, int frames) {
    float taps[BK_MOD_DELAY_NUM_TAPS];
    for (int i = 0; i < frames; i++) {
        bk_mod_delay_tick(d, in[i], taps);
        for (int t = 0; t < BK_MOD_DELAY_NUM_TAPS; t++)
            if (out[t]) out[t][i] = taps[t];
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) {
    (void)cls; return bk_mod_delay_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_mod_delay_init((bk_mod_delay *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_mod_delay_reset((bk_mod_delay *)u); }
static void  g_set(void *u, int p, float v) { bk_mod_delay_set_param((bk_mod_delay *)u, p, v); }
static float g_get(const void *u, int p) { return bk_mod_delay_get_param((const bk_mod_delay *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_mod_delay_process((bk_mod_delay *)u, in[0], out, n);
}

/* Follow the host's tempo (the taps have no beat phase to lock). */
static void g_transport(void *u, const bk_transport *t) {
    if (t->tempo > 0.0) bk_mod_delay_set_param((bk_mod_delay *)u, BK_MOD_DELAY_TEMPO, (float)t->tempo);
}

const bk_unit_class bk_mod_delay_class = {
    .id = "mod_delay",
    .name = "Mod Delay",
    .category = "control",
    .description = "Delays a control signal and outputs three copies at 1×, 2× and 3× the "
        "spacing, tempo-synced or in seconds: one LFO or envelope drives several "
        "params in a rhythmic canon.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = BK_MOD_DELAY_NUM_TAPS,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_MOD_DELAY_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_mod_delay),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .transport = g_transport,
};
