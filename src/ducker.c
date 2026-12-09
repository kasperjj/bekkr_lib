/*
 * bk_ducker — see include/bekkr/ducker.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The original read a shared transport beat that was updated once per
 * control frame (~60 Hz), so its envelope moved in small stairs. Here
 * the beat advances every sample, which gives the same curve without
 * the steps. The added `tempo` param replaces the host clock; the
 * original 0..100 `amount` maps to 0..1.
 */
#include <string.h>

#include "internal.h"
#include "dsp_tempo.h"
#include "bekkr/ducker.h"

static const char *const k_division_choices[] = DSP_DIVISION_LABELS;
static const char *const k_shape_choices[] = { "Pluck", "Linear", "Smooth" };

static const bk_param_info k_params[BK_DUCKER_NUM_PARAMS] = {
    { "division", "Division", "",
      "How often the volume dips: once per bar (1/1) down to every "
      "sixteenth. 1/4 is the four-on-the-floor pump.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 9.0f, 5.0f, DSP_NUM_DIVISIONS,
      k_division_choices },
    { "shape", "Shape", "",
      "Recovery curve after each dip: pluck snaps back exponentially, "
      "linear ramps up evenly, smooth swells back with a rounded bell.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_shape_choices },
    { "amount", "Amount", "",
      "Depth of the dip: 0 leaves the signal alone, 1 ducks to silence on "
      "every beat.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.8f, 0, NULL },
    { "tempo", "Tempo", "BPM",
      "Tempo the dips lock to. Use bk_ducker_sync to follow a host "
      "transport's position as well.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
};

static void update_derived(bk_ducker *d) {
    d->cycle_beats = dsp_division_beats((int)d->params[BK_DUCKER_DIVISION]);
    d->beat_inc = (double)d->params[BK_DUCKER_TEMPO] / 60.0 / d->sample_rate;
    d->shape = (int)d->params[BK_DUCKER_SHAPE];
}

bk_status bk_ducker_init(bk_ducker *d, float sample_rate) {
    if (!d || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(d, 0, sizeof(*d));
    d->sample_rate = sample_rate;
    for (int i = 0; i < BK_DUCKER_NUM_PARAMS; i++) d->params[i] = k_params[i].def;
    update_derived(d);
    bk_gr_meter_init(&d->gr_meter, sample_rate);
    return BK_OK;
}

void bk_ducker_reset(bk_ducker *d) {
    bk_gr_meter_clear(&d->gr_meter);
    d->beat = 0.0;
}

void bk_ducker_set_param(bk_ducker *d, int param, float value) {
    if (param < 0 || param >= BK_DUCKER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == d->params[param]) return;
    d->params[param] = v;
    update_derived(d);
}

float bk_ducker_get_param(const bk_ducker *d, int param) {
    if (param < 0 || param >= BK_DUCKER_NUM_PARAMS) return 0.0f;
    return d->params[param];
}

void bk_ducker_sync(bk_ducker *d, double beat) {
    if (beat == beat) d->beat = beat;   /* ignore NaN */
}

float bk_ducker_tick(bk_ducker *d, float input) {
    double cycles = d->beat / d->cycle_beats;
    double phase = cycles - floor(cycles);
    d->beat += d->beat_inc;

    /* Duck envelope: 1 at the start of the cycle (deepest), toward 0. */
    double duck;
    switch (d->shape) {
    case BK_DUCKER_SHAPE_LINEAR:
        duck = 1.0 - phase;
        break;
    case BK_DUCKER_SHAPE_SMOOTH: {
        double c = cos(phase * BK_PI * 0.5);
        duck = c * c;
        break;
    }
    default:
        duck = exp(-phase * 5.0);
    }

    double gain = 1.0 - (double)d->params[BK_DUCKER_AMOUNT] * duck;
    if (gain < 0.0) gain = 0.0;
    bk_gr_meter_tick_gain(&d->gr_meter, (float)gain);
    return (float)((double)input * gain);
}

void bk_ducker_process(bk_ducker *d, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_ducker_tick(d, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_ducker_init((bk_ducker *)u, sr);
}
static void  g_reset(void *u) { bk_ducker_reset((bk_ducker *)u); }
static void  g_set(void *u, int p, float v) { bk_ducker_set_param((bk_ducker *)u, p, v); }
static float g_get(const void *u, int p) { return bk_ducker_get_param((const bk_ducker *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_ducker_process((bk_ducker *)u, in[0], out[0], n);
}

static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index != 0) return NULL;
    *kind = BK_METER_GAIN_REDUCTION;
    return &((bk_ducker *)u)->gr_meter;
}

/* Follow the host: its tempo always, its beat while it plays. */
static void g_transport(void *u, const bk_transport *t) {
    bk_ducker *x = (bk_ducker *)u;
    if (t->tempo > 0.0) bk_ducker_set_param(x, BK_DUCKER_TEMPO, (float)t->tempo);
    if (t->playing && bk_transport_off_grid(x->beat, t->beat, x->beat_inc)) bk_ducker_sync(x, t->beat);
}

const bk_unit_class bk_ducker_class = {
    .id = "ducker",
    .name = "Ducker",
    .category = "dynamics",
    .description = "Tempo-locked volume dip that recovers over each beat division: the "
        "classic sidechain pump with no sidechain needed. Choose the division, "
        "recovery shape and depth.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_DUCKER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_ducker),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .transport = g_transport,
    .meter = g_meter,
};
