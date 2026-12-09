/*
 * bk_phase_distortion — see include/bekkr/phase_distortion.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original knobs: amount a (0..100) → a / 100;
 * the 0..9 slew steps → glide time constants 0.01 · 50^((step − 1) / 8)
 * s; detune in cents as before. The original's 0.3 headroom scale is
 * dropped, so the output peaks at ±1.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/phase_distortion.h"

static const char *const k_shapes[] = { "saw", "square", "pulse" };

static const bk_param_info k_params[BK_PHASE_DISTORTION_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Pitch. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "shape", "Shape", "",
      "What the sine bends toward as amount rises: saw (bright, buzzy), "
      "square (hollow) or pulse (thin, nasal).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_shapes },
    { "amount", "Amount", "",
      "Depth of the phase warp. 0 is a pure sine; higher is brighter. "
      "Sweep it like a filter cutoff.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "glide", "Glide", "s",
      "Portamento time constant for frequency changes. 0 jumps instantly.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 2.0f, 0.0f, 0, NULL },
    { "detune", "Detune", "cents",
      "Fine pitch offset, for beating against a second oscillator.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -100.0f, 100.0f, 0.0f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones. Modulate it for vibrato or slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

static double warp(double p, int shape, double amount) {
    if (amount < 0.001) return p;
    switch (shape) {
    case BK_PHASE_DISTORTION_SAW: {
        /* Breakpoint of the half cycle slides toward the start. */
        double b = 0.5 - amount * 0.45;
        if (b < 0.05) b = 0.05;
        if (p < b) return p * 0.5 / b;
        return 0.5 + (p - b) * 0.5 / (1.0 - b);
    }
    case BK_PHASE_DISTORTION_SQUARE: {
        /* Hold at the peak (0.25) and trough (0.75). */
        double w = amount * 0.20;
        double q1s = 0.25 - w, q1e = 0.25 + w;
        double q3s = 0.75 - w, q3e = 0.75 + w;
        if (q1s < 0.001) q1s = 0.001;
        if (q3e > 0.999) q3e = 0.999;
        if (p < q1s) return p * 0.25 / q1s;
        if (p < q1e) return 0.25;
        if (p < q3s) return 0.25 + (p - q1e) * 0.5 / (q3s - q1e);
        if (p < q3e) return 0.75;
        return 0.75 + (p - q3e) * 0.25 / (1.0 - q3e);
    }
    case BK_PHASE_DISTORTION_PULSE: {
        /* First half of the cycle compressed into [0, b). */
        double b = 0.5 - amount * 0.45;
        if (b < 0.05) b = 0.05;
        if (p < 0.5) return p * b / 0.5;
        return b + (p - 0.5) * (1.0 - b) / 0.5;
    }
    }
    return p;
}

static void update_derived(bk_phase_distortion *o, int param) {
    const int all = param < 0;
    if (all || param == BK_PHASE_DISTORTION_GLIDE)
        o->glide_coef = voice_glide_coef(o->params[BK_PHASE_DISTORTION_GLIDE], o->sample_rate);
    if (all || param == BK_PHASE_DISTORTION_DETUNE)
        o->detune_mult = pow(2.0, (double)o->params[BK_PHASE_DISTORTION_DETUNE] / 1200.0);
    if (all || param == BK_PHASE_DISTORTION_BEND)
        o->bend_mult = voice_semitones(o->params[BK_PHASE_DISTORTION_BEND]);
}

bk_status bk_phase_distortion_init(bk_phase_distortion *o, float sample_rate) {
    if (!o || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(o, 0, sizeof(*o));
    o->sample_rate = sample_rate;
    for (int i = 0; i < BK_PHASE_DISTORTION_NUM_PARAMS; i++) o->params[i] = k_params[i].def;
    update_derived(o, -1);
    bk_phase_distortion_reset(o);
    return BK_OK;
}

void bk_phase_distortion_reset(bk_phase_distortion *o) {
    o->phase = 0.0;
    o->freq = o->params[BK_PHASE_DISTORTION_FREQUENCY];
}

void bk_phase_distortion_set_param(bk_phase_distortion *o, int param, float value) {
    if (param < 0 || param >= BK_PHASE_DISTORTION_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == o->params[param]) return;
    o->params[param] = v;
    update_derived(o, param);
}

float bk_phase_distortion_get_param(const bk_phase_distortion *o, int param) {
    if (param < 0 || param >= BK_PHASE_DISTORTION_NUM_PARAMS) return 0.0f;
    return o->params[param];
}

void bk_phase_distortion_note_on(bk_phase_distortion *o, float frequency, float velocity) {
    (void)velocity;
    bk_phase_distortion_set_param(o, BK_PHASE_DISTORTION_FREQUENCY, frequency);
}

float bk_phase_distortion_tick(bk_phase_distortion *o) {
    o->freq = voice_glide(o->freq, o->params[BK_PHASE_DISTORTION_FREQUENCY], o->glide_coef);

    double dt = o->freq * o->detune_mult * o->bend_mult / o->sample_rate;
    if (dt > 0.5) dt = 0.5;
    double phase = o->phase;
    double w = warp(phase, (int)o->params[BK_PHASE_DISTORTION_SHAPE],
                    (double)o->params[BK_PHASE_DISTORTION_AMOUNT]);
    double x = sin(BK_TWO_PI * w);

    phase += dt;
    if (phase >= 1.0) phase -= 1.0;
    o->phase = phase;
    return (float)x;
}

void bk_phase_distortion_process(bk_phase_distortion *o, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_phase_distortion_tick(o);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_phase_distortion_init((bk_phase_distortion *)u, sr);
}
static void  g_reset(void *u) { bk_phase_distortion_reset((bk_phase_distortion *)u); }
static void  g_set(void *u, int p, float v) { bk_phase_distortion_set_param((bk_phase_distortion *)u, p, v); }
static float g_get(const void *u, int p) { return bk_phase_distortion_get_param((const bk_phase_distortion *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_phase_distortion_process((bk_phase_distortion *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    bk_phase_distortion_note_on((bk_phase_distortion *)u, hz, vel);
}

const bk_unit_class bk_phase_distortion_class = {
    .id = "phase_distortion",
    .name = "Phase Distortion Oscillator",
    .category = "oscillator",
    .description = "A sine whose phase is bent toward a saw, square or pulse shape. "
        "Amount sweeps from pure sine to bright and glassy, like a filter with a "
        "digital edge.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_PHASE_DISTORTION_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_phase_distortion),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
};
