/*
 * bk_fm_osc — see include/bekkr/fm_osc.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/fm_osc.h"

static const bk_param_info k_params[BK_FM_OSC_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Carrier pitch. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "ratio", "Ratio", "",
      "Modulator frequency as a multiple of the carrier. Whole numbers sound "
      "harmonic (organ, electric piano); 1.5, 2.5, 3.5 or 1.41 sound like bells.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.25f, 16.0f, 2.0f, 0, NULL },
    { "index", "Index", "rad",
      "Modulation depth: 0 is a pure sine, 2 to 4 bright, 6 to 8 harsh and metallic.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 8.0f, 4.0f, 0, NULL },
    { "glide", "Glide", "s",
      "Portamento time constant when a note moves legato (or the frequency is set). "
      "0 jumps.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 2.0f, 0.0f, 0, NULL },
    { "detune", "Detune", "cents",
      "Fine pitch offset of both operators.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -100.0f, 100.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_fm_osc *o, int param) {
    const int all = param < 0;
    if (all || param == BK_FM_OSC_GLIDE)
        o->glide_coef = voice_glide_coef(o->params[BK_FM_OSC_GLIDE], o->sample_rate);
    if (all || param == BK_FM_OSC_DETUNE)
        o->pitch_mult = pow(2.0, (double)o->params[BK_FM_OSC_DETUNE] / 1200.0);
}

bk_status bk_fm_osc_init(bk_fm_osc *o, float sample_rate) {
    if (!o || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(o, 0, sizeof(*o));
    o->sample_rate = sample_rate;
    for (int i = 0; i < BK_FM_OSC_NUM_PARAMS; i++) o->params[i] = k_params[i].def;
    update_derived(o, -1);
    bk_fm_osc_reset(o);
    return BK_OK;
}

void bk_fm_osc_reset(bk_fm_osc *o) {
    o->car_phase = o->mod_phase = 0.0;
    o->note = 0.0f;
    o->freq = o->params[BK_FM_OSC_FREQUENCY];
}

void bk_fm_osc_set_param(bk_fm_osc *o, int param, float value) {
    if (param < 0 || param >= BK_FM_OSC_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == o->params[param]) return;
    o->params[param] = v;
    update_derived(o, param);
}

float bk_fm_osc_get_param(const bk_fm_osc *o, int param) {
    if (param < 0 || param >= BK_FM_OSC_NUM_PARAMS) return 0.0f;
    return o->params[param];
}

void bk_fm_osc_note_on(bk_fm_osc *o, float frequency, float velocity) {
    (void)velocity;
    if (!(frequency > 0.0f)) return;
    bk_fm_osc_set_param(o, BK_FM_OSC_FREQUENCY, frequency);
    if (o->note <= 0.0f) o->freq = o->params[BK_FM_OSC_FREQUENCY];
    o->note = frequency;
}

void bk_fm_osc_note_off(bk_fm_osc *o) {
    o->note = 0.0f;
}

static inline double wrap01(double p) {
    if (p >= 1.0) p -= floor(p);
    return p;
}

float bk_fm_osc_tick(bk_fm_osc *o) {
    o->freq = voice_glide(o->freq, o->params[BK_FM_OSC_FREQUENCY], o->glide_coef);
    double fc = o->freq * o->pitch_mult;
    double car_dt = fc / o->sample_rate;
    double mod_dt = car_dt * (double)o->params[BK_FM_OSC_RATIO];
    if (car_dt > 0.5) car_dt = 0.5;
    if (mod_dt > 0.5) mod_dt = 0.5;

    double m = sin(BK_TWO_PI * o->mod_phase);
    double s = sin(BK_TWO_PI * o->car_phase + (double)o->params[BK_FM_OSC_INDEX] * m);

    o->car_phase = wrap01(o->car_phase + car_dt);
    o->mod_phase = wrap01(o->mod_phase + mod_dt);
    return (float)s;
}

void bk_fm_osc_process(bk_fm_osc *o, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_fm_osc_tick(o);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_fm_osc_init((bk_fm_osc *)u, sr);
}
static void  g_reset(void *u) { bk_fm_osc_reset((bk_fm_osc *)u); }
static void  g_set(void *u, int p, float v) { bk_fm_osc_set_param((bk_fm_osc *)u, p, v); }
static float g_get(const void *u, int p) { return bk_fm_osc_get_param((const bk_fm_osc *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_fm_osc_process((bk_fm_osc *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_fm_osc_note_on((bk_fm_osc *)u, hz, vel); }
/* Note contract: only the held note frees the oscillator. */
static void  g_note_off(void *u, float hz) {
    bk_fm_osc *o = (bk_fm_osc *)u;
    if (o->note > 0.0f && bk_same_note(hz, o->note)) bk_fm_osc_note_off(o);
}

const bk_unit_class bk_fm_osc_class = {
    .id = "fm_osc",
    .name = "FM Oscillator",
    .category = "oscillator",
    .description = "Sustained two-operator FM: a sine carrier phase-modulated by a sine "
        "at a set ratio. Bells and metal at inharmonic ratios, organs and electric "
        "pianos at whole ones; no envelope of its own.",
    .references = "J. M. Chowning, \"The synthesis of complex audio spectra by means of "
        "frequency modulation\", J. Audio Eng. Soc. 21(7), 1973.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_FM_OSC_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_fm_osc),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
};
