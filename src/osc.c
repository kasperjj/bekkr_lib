/*
 * bk_osc — see include/bekkr/osc.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/osc.h"

static const char *const k_waveforms[] = { "sine", "triangle", "saw", "square" };

static const bk_param_info k_params[BK_OSC_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Pitch. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "waveform", "Waveform", "",
      "Sine (pure), triangle (soft, odd harmonics), saw (bright, all "
      "harmonics) or square (hollow, odd harmonics).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 3.0f, 0.0f, 4, k_waveforms },
    { "glide", "Glide", "s",
      "Portamento time constant for frequency changes. 0 jumps instantly; "
      "0.01 is a quick slide, 0.5 a slow swoop.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 2.0f, 0.0f, 0, NULL },
    { "detune", "Detune", "cents",
      "Fine pitch offset, for beating against a second oscillator.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -100.0f, 100.0f, 0.0f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones, applied after glide. Modulate it for "
      "vibrato or one-shot slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_osc *o, int param) {
    const int all = param < 0;
    if (all || param == BK_OSC_GLIDE) {
        double glide = o->params[BK_OSC_GLIDE];
        o->glide_coef = (glide <= 0.0) ? 1.0 : bk_onepole_tau(glide, o->sample_rate);
    }
    if (all || param == BK_OSC_DETUNE || param == BK_OSC_BEND) {
        double cents = (double)o->params[BK_OSC_DETUNE] + 100.0 * (double)o->params[BK_OSC_BEND];
        o->pitch_mult = pow(2.0, cents / 1200.0);
    }
}

bk_status bk_osc_init(bk_osc *o, float sample_rate) {
    if (!o || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(o, 0, sizeof(*o));
    o->sample_rate = sample_rate;
    for (int i = 0; i < BK_OSC_NUM_PARAMS; i++) o->params[i] = k_params[i].def;
    update_derived(o, -1);
    bk_osc_reset(o);
    return BK_OK;
}

void bk_osc_reset(bk_osc *o) {
    o->phase = 0.0;
    o->freq = o->params[BK_OSC_FREQUENCY];
}

void bk_osc_set_param(bk_osc *o, int param, float value) {
    if (param < 0 || param >= BK_OSC_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == o->params[param]) return;
    o->params[param] = v;
    update_derived(o, param);
}

float bk_osc_get_param(const bk_osc *o, int param) {
    if (param < 0 || param >= BK_OSC_NUM_PARAMS) return 0.0f;
    return o->params[param];
}

float bk_osc_tick(bk_osc *o) {
    double target = o->params[BK_OSC_FREQUENCY];
    o->freq += (target - o->freq) * o->glide_coef;

    double dt = o->freq * o->pitch_mult / o->sample_rate;
    if (dt > 0.5) dt = 0.5;
    double phase = o->phase;
    double s;

    switch ((int)o->params[BK_OSC_WAVEFORM]) {
    default:
    case BK_OSC_SINE:
        s = sin(BK_TWO_PI * phase);
        break;
    case BK_OSC_TRIANGLE:
        s = (phase < 0.5) ? (4.0 * phase - 1.0) : (3.0 - 4.0 * phase);
        break;
    case BK_OSC_SAW:
        s = 2.0 * phase - 1.0;
        s -= bk_polyblep(phase, dt);
        break;
    case BK_OSC_SQUARE: {
        double p2 = phase + 0.5;
        if (p2 >= 1.0) p2 -= 1.0;
        s = (phase < 0.5) ? 1.0 : -1.0;
        s += bk_polyblep(phase, dt);
        s -= bk_polyblep(p2, dt);
        break;
    }
    }

    phase += dt;
    if (phase >= 1.0) phase -= 1.0;
    o->phase = phase;
    return (float)s;
}

void bk_osc_process(bk_osc *o, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_osc_tick(o);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_osc_init((bk_osc *)u, sr);
}
static void  g_reset(void *u) { bk_osc_reset((bk_osc *)u); }
static void  g_set(void *u, int p, float v) { bk_osc_set_param((bk_osc *)u, p, v); }
static float g_get(const void *u, int p) { return bk_osc_get_param((const bk_osc *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_osc_process((bk_osc *)u, out[0], n);
}

static void  g_note_on(void *u, float hz, float vel) {
    (void)vel;
    bk_osc_set_param((bk_osc *)u, BK_OSC_FREQUENCY, hz);
}

const bk_unit_class bk_osc_class = {
    .id = "osc",
    .name = "Oscillator",
    .category = "oscillator",
    .description = "Sine, triangle, and anti-aliased saw and square, clean across the "
        "whole range, with glide, fine detune and pitch bend.",
    .references = "V. Valimaki and A. Huovilainen, \"Antialiasing oscillators in "
        "subtractive synthesis\", IEEE Signal Processing Magazine 24(2), 2007.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_OSC_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_osc),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
};
