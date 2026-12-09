/*
 * bk_lfo — see include/bekkr/lfo.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Consolidates the original lfo (beat-synced sine / saw / triangle,
 * 1 .. 64 beats per cycle) and lfo-slow (wall-clock cycles of 1 minute
 * to 2 hours, plus square). The original updated once per video frame
 * and produced 0 .. 1; here the wave runs per sample and is bipolar
 * (its (v − 0.5)·2 at the target). Kept: beat-locked phase when the
 * rate is steady, integrated phase for smooth FM when it is modulated
 * — reworked as a phase-locked loop so the two never need switching.
 * Added: free Hz rate, saw down, pulse width / triangle skew, edge
 * smoothing, phase offset, note retrigger, quadrature output.
 */
#include <string.h>

#include "internal.h"
#include "modsource_common.h"
#include "bekkr/lfo.h"

static const char *const k_shapes[] = { "Sine", "Triangle", "Saw up", "Saw down", "Square" };
static const char *const k_sync[] = BK_MOD_SYNC_LABELS("Off");

static const bk_param_info k_params[BK_LFO_NUM_PARAMS] = {
    { "shape", "Shape", "",
      "Wave shape: sine (smooth swell), triangle (even sweep), saw up "
      "(rise then drop), saw down (drop then rise) or square (switches "
      "between two values).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 4.0f, 0.0f, 5, k_shapes },
    { "rate", "Rate", "Hz",
      "Cycles per second when free-running: 0.05 Hz drifts over 20 s, "
      "5 Hz is a vibrato, 50 Hz growls. In slow mode the same value counts "
      "cycles per minute. Ignored when synced.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 100.0f, 1.0f, 0, NULL },
    { "slow", "Slow", "",
      "Slow mode: rate counts cycles per minute instead of per second, "
      "from one cycle every 100 minutes to 100 per minute. For drifts "
      "across a whole song section.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "sync", "Sync", "",
      "Lock the cycle length to the tempo, from 16 bars down to a 1/32 "
      "note. Off runs freely at rate.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, (float)(BK_MOD_NUM_SYNC - 1), 0.0f,
      BK_MOD_NUM_SYNC, k_sync },
    { "tempo", "Tempo", "BPM",
      "Tempo the synced cycle follows. Use bk_lfo_sync to follow a host "
      "transport's position as well.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
    { "phase", "Phase", "",
      "Phase offset in cycles: 0.25 runs a quarter cycle ahead. Offset "
      "two LFOs to make them move in a chase; also the restart point "
      "for retrigger.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "width", "Width", "",
      "Triangle: where the peak sits (0 = falling ramp, 0.5 = even, 1 = "
      "rising saw). Square: pulse width, the share of the cycle spent "
      "high.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "smooth", "Smooth", "",
      "Rounds hard edges, scaled to the cycle: 0 keeps them sharp, 0.1 "
      "just takes the click off a square, 1 melts it toward a sine.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "retrigger", "Retrigger", "",
      "Restart the cycle from phase on every note, so each note gets the "
      "same sweep. When synced the grid restarts with it.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

double bk_lfo_sync_beats(int sync) { return bk_mod_sync_beats(sync); }

static void update_derived(bk_lfo *l) {
    double sr = l->sample_rate;
    l->beat_inc = (double)l->params[BK_LFO_TEMPO] / 60.0 / sr;
    l->cycle_beats = bk_mod_sync_beats((int)l->params[BK_LFO_SYNC]);
    if (l->cycle_beats > 0.0) {
        l->inc = l->beat_inc / l->cycle_beats;
    } else {
        double hz = l->params[BK_LFO_RATE];
        if (l->params[BK_LFO_SLOW] != 0.0f) hz /= 60.0;
        l->inc = hz / sr;
    }
    if (l->inc > 0.5) l->inc = 0.5;
    double smooth = l->params[BK_LFO_SMOOTH];
    if (smooth <= 0.0) {
        l->smooth_coef = 1.0;
    } else {
        double tau_samples = smooth / (8.0 * l->inc);   /* up to 1/8 cycle */
        l->smooth_coef = 1.0 - exp(-1.0 / tau_samples);
    }
}

bk_status bk_lfo_init(bk_lfo *l, float sample_rate) {
    if (!l || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(l, 0, sizeof(*l));
    l->sample_rate = sample_rate;
    for (int i = 0; i < BK_LFO_NUM_PARAMS; i++) l->params[i] = k_params[i].def;
    update_derived(l);
    bk_lfo_reset(l);
    return BK_OK;
}

static double wave(int shape, double p, double width) {
    switch (shape) {
    case BK_LFO_TRIANGLE: {
        double w = bk_clampd(width, 1e-4, 1.0 - 1e-4);
        return p < w ? -1.0 + 2.0 * p / w : 1.0 - 2.0 * (p - w) / (1.0 - w);
    }
    case BK_LFO_SAW_UP:   return 2.0 * p - 1.0;
    case BK_LFO_SAW_DOWN: return 1.0 - 2.0 * p;
    case BK_LFO_SQUARE: {
        double w = bk_clampd(width, 0.01, 0.99);
        return p < w ? 1.0 : -1.0;
    }
    default:              return sin(BK_TWO_PI * p);
    }
}

void bk_lfo_reset(bk_lfo *l) {
    l->beat = 0.0;
    l->phase = 0.0;
    int shape = (int)l->params[BK_LFO_SHAPE];
    double p = bk_mod_frac((double)l->params[BK_LFO_PHASE]);
    l->z[0] = wave(shape, p, l->params[BK_LFO_WIDTH]);
    l->z[1] = wave(shape, bk_mod_frac(p + 0.25), l->params[BK_LFO_WIDTH]);
}

void bk_lfo_set_param(bk_lfo *l, int param, float value) {
    if (param < 0 || param >= BK_LFO_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == l->params[param]) return;
    l->params[param] = v;
    update_derived(l);
}

float bk_lfo_get_param(const bk_lfo *l, int param) {
    if (param < 0 || param >= BK_LFO_NUM_PARAMS) return 0.0f;
    return l->params[param];
}

void bk_lfo_sync(bk_lfo *l, double beat) {
    bk_mod_clock_sync(&l->beat, &l->phase, beat, l->cycle_beats);
}

void bk_lfo_retrigger(bk_lfo *l) {
    l->beat = 0.0;
    l->phase = 0.0;
}

float bk_lfo_tick(bk_lfo *l, float *quadrature) {
    int shape = (int)l->params[BK_LFO_SHAPE];
    double width = l->params[BK_LFO_WIDTH];
    double p = bk_mod_frac(l->phase + (double)l->params[BK_LFO_PHASE]);
    double a = wave(shape, p, width);
    double b = wave(shape, bk_mod_frac(p + 0.25), width);
    l->z[0] += (a - l->z[0]) * l->smooth_coef;
    l->z[1] += (b - l->z[1]) * l->smooth_coef;
    bk_mod_clock_tick(&l->beat, &l->phase, l->inc, l->beat_inc, l->cycle_beats);
    if (quadrature) *quadrature = (float)l->z[1];
    return (float)l->z[0];
}

void bk_lfo_process(bk_lfo *l, float *out, float *quadrature, int frames) {
    for (int i = 0; i < frames; i++) {
        float q;
        out[i] = bk_lfo_tick(l, &q);
        if (quadrature) quadrature[i] = q;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static const bk_port_info k_outputs[2] = {
    { "out", "Out", "", "The wave, -1 .. 1.", BK_PORT_CONTROL, -1.0f, 1.0f },
    { "quadrature", "Quadrature", "",
      "The same wave a quarter cycle later, -1 .. 1: pair with out for "
      "circular panning or two-axis motion.", BK_PORT_CONTROL, -1.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_lfo_init((bk_lfo *)u, sr);
}
static void  g_reset(void *u) { bk_lfo_reset((bk_lfo *)u); }
static void  g_set(void *u, int p, float v) { bk_lfo_set_param((bk_lfo *)u, p, v); }
static float g_get(const void *u, int p) { return bk_lfo_get_param((const bk_lfo *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_lfo_process((bk_lfo *)u, out[0], out[1], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz; (void)vel;
    bk_lfo *l = (bk_lfo *)u;
    if (l->params[BK_LFO_RETRIGGER] != 0.0f) bk_lfo_retrigger(l);
}

/* Follow the host: its tempo always, its beat while it plays. */
static void g_transport(void *u, const bk_transport *t) {
    bk_lfo *x = (bk_lfo *)u;
    if (t->tempo > 0.0) bk_lfo_set_param(x, BK_LFO_TEMPO, (float)t->tempo);
    if (t->playing && bk_transport_off_grid(x->beat, t->beat, x->beat_inc)) bk_lfo_sync(x, t->beat);
}

const bk_unit_class bk_lfo_class = {
    .id = "lfo",
    .name = "LFO",
    .category = "control",
    .description = "Low-frequency oscillator: sine, triangle, saw up/down and square with "
        "skew/pulse width and edge smoothing. Free-running from one cycle per 100 "
        "minutes to 100 Hz, or tempo-synced from 16 bars to 1/32 with the phase "
        "locked to the beat grid. Rate changes bend the wave smoothly. Optional "
        "retrigger on notes; quadrature second output.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 2,
    .outputs = k_outputs,
    .num_params = BK_LFO_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_lfo),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .transport = g_transport,
    .note_on = g_note_on,
};
