/*
 * bk_morph_osc — see include/bekkr/morph_osc.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "voice_common.h"
#include "dsp_rng.h"
#include "bekkr/morph_osc.h"

static const bk_param_info k_params[BK_MORPH_OSC_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Pitch. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "shape", "Shape", "",
      "Waveform morph: 0 sine (pure), 1 triangle (soft), 2 saw (bright), 3 square "
      "(hollow); values in between crossfade the neighbours.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 3.0f, 2.0f, 0, NULL },
    { "glide", "Glide", "s",
      "Portamento time constant when a note moves legato (or the frequency is set). "
      "0 jumps; 0.05 is a quick slide, 0.5 a slow swoop.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 2.0f, 0.0f, 0, NULL },
    { "detune", "Detune", "cents",
      "Fine pitch offset, for beating against a second oscillator.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -100.0f, 100.0f, 0.0f, 0, NULL },
    { "drift", "Drift", "cents",
      "Random detune per instance (half to all of this, up or down, fixed by the "
      "seed). Voices of a poly drift apart for a warm, slightly chorused chord.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 50.0f, 0.0f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones, applied after glide.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_morph_osc *o, int param) {
    const int all = param < 0;
    if (all || param == BK_MORPH_OSC_GLIDE)
        o->glide_coef = voice_glide_coef(o->params[BK_MORPH_OSC_GLIDE], o->sample_rate);
    if (all || param == BK_MORPH_OSC_DETUNE || param == BK_MORPH_OSC_DRIFT ||
        param == BK_MORPH_OSC_BEND) {
        double cents = (double)o->params[BK_MORPH_OSC_DETUNE] +
                       o->drift_unit * (double)o->params[BK_MORPH_OSC_DRIFT] +
                       100.0 * (double)o->params[BK_MORPH_OSC_BEND];
        o->pitch_mult = pow(2.0, cents / 1200.0);
    }
}

void bk_morph_osc_seed(bk_morph_osc *o, uint32_t seed) {
    o->seed = dsp_rng_seed(seed);
    uint32_t r = o->seed;
    dsp_rng_u32(&r);
    dsp_rng_u32(&r);
    double u = dsp_rng_unit(&r);
    int up = (int)(dsp_rng_u32(&r) >> 31);
    o->drift_unit = (up ? 1.0 : -1.0) * (0.5 + 0.5 * u);
    update_derived(o, BK_MORPH_OSC_DRIFT);
}

bk_status bk_morph_osc_init(bk_morph_osc *o, float sample_rate) {
    if (!o || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(o, 0, sizeof(*o));
    o->sample_rate = sample_rate;
    for (int i = 0; i < BK_MORPH_OSC_NUM_PARAMS; i++) o->params[i] = k_params[i].def;
    bk_morph_osc_seed(o, 0u);
    update_derived(o, -1);
    bk_morph_osc_reset(o);
    return BK_OK;
}

void bk_morph_osc_reset(bk_morph_osc *o) {
    o->phase = 0.0;
    o->note = 0.0f;
    o->freq = o->params[BK_MORPH_OSC_FREQUENCY];
}

void bk_morph_osc_set_param(bk_morph_osc *o, int param, float value) {
    if (param < 0 || param >= BK_MORPH_OSC_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == o->params[param]) return;
    o->params[param] = v;
    update_derived(o, param);
}

float bk_morph_osc_get_param(const bk_morph_osc *o, int param) {
    if (param < 0 || param >= BK_MORPH_OSC_NUM_PARAMS) return 0.0f;
    return o->params[param];
}

void bk_morph_osc_note_on(bk_morph_osc *o, float frequency, float velocity) {
    (void)velocity;
    if (!(frequency > 0.0f)) return;
    bk_morph_osc_set_param(o, BK_MORPH_OSC_FREQUENCY, frequency);
    if (o->note <= 0.0f) o->freq = o->params[BK_MORPH_OSC_FREQUENCY];
    o->note = frequency;
}

void bk_morph_osc_note_off(bk_morph_osc *o) {
    o->note = 0.0f;
}

/* The four phase-aligned waves at `phase`; saw and square include their
 * polyBLEP corrections. */
static double wave(int w, double phase, double dt) {
    switch (w) {
    case 0:
        return -cos(BK_TWO_PI * phase);
    case 1:
        return (phase < 0.5) ? (4.0 * phase - 1.0) : (3.0 - 4.0 * phase);
    case 2:
        return 2.0 * phase - 1.0 - bk_polyblep(phase, dt);
    default: {
        double p2 = phase + 0.5;
        if (p2 >= 1.0) p2 -= 1.0;
        double s = (phase < 0.5) ? -1.0 : 1.0;
        return s - bk_polyblep(phase, dt) + bk_polyblep(p2, dt);
    }
    }
}

float bk_morph_osc_tick(bk_morph_osc *o) {
    o->freq = voice_glide(o->freq, o->params[BK_MORPH_OSC_FREQUENCY], o->glide_coef);

    double dt = o->freq * o->pitch_mult / o->sample_rate;
    if (dt > 0.5) dt = 0.5;
    double phase = o->phase;

    double shape = o->params[BK_MORPH_OSC_SHAPE];
    int w = (int)shape;
    if (w > 2) w = 2;
    double f = shape - (double)w;
    double s = wave(w, phase, dt);
    if (f > 0.0) s += f * (wave(w + 1, phase, dt) - s);

    phase += dt;
    if (phase >= 1.0) phase -= 1.0;
    o->phase = phase;
    return (float)s;
}

void bk_morph_osc_process(bk_morph_osc *o, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_morph_osc_tick(o);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_morph_osc_init((bk_morph_osc *)u, sr);
}
static void  g_reset(void *u) { bk_morph_osc_reset((bk_morph_osc *)u); }
static void  g_set(void *u, int p, float v) { bk_morph_osc_set_param((bk_morph_osc *)u, p, v); }
static float g_get(const void *u, int p) { return bk_morph_osc_get_param((const bk_morph_osc *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_morph_osc_process((bk_morph_osc *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_morph_osc_note_on((bk_morph_osc *)u, hz, vel); }
/* Note contract: only the held note frees the oscillator. */
static void  g_note_off(void *u, float hz) {
    bk_morph_osc *o = (bk_morph_osc *)u;
    if (o->note > 0.0f && bk_same_note(hz, o->note)) bk_morph_osc_note_off(o);
}
static void  g_seed(void *u, uint32_t seed) { bk_morph_osc_seed((bk_morph_osc *)u, seed); }

const bk_unit_class bk_morph_osc_class = {
    .id = "morph_osc",
    .name = "Morphing Oscillator",
    .category = "oscillator",
    .description = "One oscillator that morphs continuously from sine through triangle "
        "and saw to square, with legato glide and a per-voice random drift for "
        "warm, slightly detuned chords.",
    .references = "V. Valimaki and A. Huovilainen, \"Antialiasing oscillators in "
        "subtractive synthesis\", IEEE Signal Processing Magazine 24(2), 2007.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_MORPH_OSC_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_morph_osc),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
    .seed = g_seed,
};
