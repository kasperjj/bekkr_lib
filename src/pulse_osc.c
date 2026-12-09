/*
 * bk_pulse_osc — see include/bekkr/pulse_osc.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original knobs: width w (1..99) → w / 100;
 * the 0..9 slew steps → glide time constants 0.01 · 50^((step − 1) / 8)
 * s; detune is in cents as before. The original's 0.3 headroom scale is
 * dropped, so the output peaks at ±1.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/pulse_osc.h"

static const bk_param_info k_params[BK_PULSE_OSC_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Pitch. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "width", "Width", "",
      "Duty cycle: the fraction of each cycle spent high. 0.5 is a hollow "
      "square; narrow pulses are thin and nasal. Sweep it with an LFO for "
      "the classic PWM shimmer.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.01f, 0.99f, 0.5f, 0, NULL },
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

static void update_derived(bk_pulse_osc *o, int param) {
    const int all = param < 0;
    if (all || param == BK_PULSE_OSC_GLIDE)
        o->glide_coef = voice_glide_coef(o->params[BK_PULSE_OSC_GLIDE], o->sample_rate);
    if (all || param == BK_PULSE_OSC_DETUNE)
        o->detune_mult = pow(2.0, (double)o->params[BK_PULSE_OSC_DETUNE] / 1200.0);
    if (all || param == BK_PULSE_OSC_BEND)
        o->bend_mult = voice_semitones(o->params[BK_PULSE_OSC_BEND]);
}

bk_status bk_pulse_osc_init(bk_pulse_osc *o, float sample_rate) {
    if (!o || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(o, 0, sizeof(*o));
    o->sample_rate = sample_rate;
    for (int i = 0; i < BK_PULSE_OSC_NUM_PARAMS; i++) o->params[i] = k_params[i].def;
    update_derived(o, -1);
    bk_pulse_osc_reset(o);
    return BK_OK;
}

void bk_pulse_osc_reset(bk_pulse_osc *o) {
    o->phase = 0.0;
    o->freq = o->params[BK_PULSE_OSC_FREQUENCY];
}

void bk_pulse_osc_set_param(bk_pulse_osc *o, int param, float value) {
    if (param < 0 || param >= BK_PULSE_OSC_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == o->params[param]) return;
    o->params[param] = v;
    update_derived(o, param);
}

float bk_pulse_osc_get_param(const bk_pulse_osc *o, int param) {
    if (param < 0 || param >= BK_PULSE_OSC_NUM_PARAMS) return 0.0f;
    return o->params[param];
}

void bk_pulse_osc_note_on(bk_pulse_osc *o, float frequency, float velocity) {
    (void)velocity;
    bk_pulse_osc_set_param(o, BK_PULSE_OSC_FREQUENCY, frequency);
}

float bk_pulse_osc_tick(bk_pulse_osc *o) {
    o->freq = voice_glide(o->freq, o->params[BK_PULSE_OSC_FREQUENCY], o->glide_coef);

    double dt = o->freq * o->detune_mult * o->bend_mult / o->sample_rate;
    if (dt > 0.5) dt = 0.5;
    double phase = o->phase;
    double width = o->params[BK_PULSE_OSC_WIDTH];

    double x = (phase < width) ? 1.0 : -1.0;
    x += bk_polyblep(phase, dt);          /* rising edge at 0 */
    double fall = phase - width;
    if (fall < 0.0) fall += 1.0;
    x -= bk_polyblep(fall, dt);           /* falling edge at width */

    phase += dt;
    if (phase >= 1.0) phase -= 1.0;
    o->phase = phase;
    return (float)x;
}

void bk_pulse_osc_process(bk_pulse_osc *o, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_pulse_osc_tick(o);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_pulse_osc_init((bk_pulse_osc *)u, sr);
}
static void  g_reset(void *u) { bk_pulse_osc_reset((bk_pulse_osc *)u); }
static void  g_set(void *u, int p, float v) { bk_pulse_osc_set_param((bk_pulse_osc *)u, p, v); }
static float g_get(const void *u, int p) { return bk_pulse_osc_get_param((const bk_pulse_osc *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_pulse_osc_process((bk_pulse_osc *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_pulse_osc_note_on((bk_pulse_osc *)u, hz, vel); }

const bk_unit_class bk_pulse_osc_class = {
    .id = "pulse_osc",
    .name = "Pulse Oscillator",
    .category = "oscillator",
    .description = "Anti-aliased pulse wave with variable width. Sweep the width for "
        "the classic PWM shimmer on strings and pads, or fix it for hollow to "
        "nasal tones.",
    .references = "V. Valimaki and A. Huovilainen, \"Antialiasing oscillators in "
        "subtractive synthesis\", IEEE Signal Processing Magazine 24(2), 2007.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_PULSE_OSC_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_pulse_osc),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
};
