/*
 * bk_formant_osc — see include/bekkr/formant_osc.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: morph → /100; width w
 * → resonance w / 100 (Q = 5 + 25 · resonance, as before: the original
 * called it "width", but higher values narrow the peaks). The
 * original's 0.3 headroom scale is dropped. Even so the voice is quiet
 * (peaks around 0.1 .. 0.5): narrow bandpasses keep only a slice of the
 * saw's energy.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/formant_osc.h"

/* Approximate sung-vowel formants F1, F2, F3 in Hz. */
static const double k_vowels[5][3] = {
    { 700.0, 1220.0, 2600.0 },  /* ah */
    { 530.0, 1840.0, 2480.0 },  /* eh */
    { 270.0, 2290.0, 3010.0 },  /* ee */
    { 570.0,  840.0, 2410.0 },  /* oh */
    { 300.0,  870.0, 2240.0 },  /* oo */
};
static const double k_formant_amps[3] = { 1.0, 0.7, 0.4 };
static const char *const k_vowel_labels[] = { "ah", "eh", "ee", "oh", "oo" };

static const bk_param_info k_params[BK_FORMANT_OSC_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Pitch. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "vowel", "Vowel", "",
      "The vowel sung: ah, eh, ee, oh or oo.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 4.0f, 0.0f, 5, k_vowel_labels },
    { "morph", "Morph", "",
      "Blend toward the next vowel in the list (oo wraps to ah). Modulate "
      "it to make the synth talk.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "resonance", "Resonance", "",
      "Sharpness of the formant peaks: low is open and breathy, high is "
      "narrow and vocal.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones. Modulate it for vibrato or slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_formant_osc *f, int param) {
    const int all = param < 0;
    if (all || param == BK_FORMANT_OSC_VOWEL || param == BK_FORMANT_OSC_MORPH) {
        double sr = f->sample_rate;
        int v = (int)f->params[BK_FORMANT_OSC_VOWEL];
        int next = (v + 1) % 5;
        double m = f->params[BK_FORMANT_OSC_MORPH];
        for (int k = 0; k < 3; k++) {
            double hz = k_vowels[v][k] * (1.0 - m) + k_vowels[next][k] * m;
            if (hz > sr * 0.45) hz = sr * 0.45;
            f->g[k] = tan(BK_PI * hz / sr);
        }
    }
    f->inv_q = 1.0 / (5.0 + (double)f->params[BK_FORMANT_OSC_RESONANCE] * 25.0);
    if (all || param == BK_FORMANT_OSC_BEND)
        f->bend_mult = voice_semitones(f->params[BK_FORMANT_OSC_BEND]);
}

bk_status bk_formant_osc_init(bk_formant_osc *f, float sample_rate) {
    if (!f || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    for (int i = 0; i < BK_FORMANT_OSC_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f, -1);
    bk_formant_osc_reset(f);
    return BK_OK;
}

void bk_formant_osc_reset(bk_formant_osc *f) {
    f->phase = 0.0;
    memset(f->ic1, 0, sizeof(f->ic1));
    memset(f->ic2, 0, sizeof(f->ic2));
}

void bk_formant_osc_set_param(bk_formant_osc *f, int param, float value) {
    if (param < 0 || param >= BK_FORMANT_OSC_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f, param);
}

float bk_formant_osc_get_param(const bk_formant_osc *f, int param) {
    if (param < 0 || param >= BK_FORMANT_OSC_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

void bk_formant_osc_note_on(bk_formant_osc *f, float frequency, float velocity) {
    (void)velocity;
    bk_formant_osc_set_param(f, BK_FORMANT_OSC_FREQUENCY, frequency);
}

float bk_formant_osc_tick(bk_formant_osc *f) {
    double freq = (double)f->params[BK_FORMANT_OSC_FREQUENCY] * f->bend_mult;
    double dt = freq / f->sample_rate;
    if (dt > 0.5) dt = 0.5;
    double phase = f->phase;

    double source = 2.0 * phase - 1.0 - bk_polyblep(phase, dt);
    phase += dt;
    if (phase >= 1.0) phase -= 1.0;
    f->phase = phase;

    /* Trapezoidal state-variable bandpass per formant. */
    double k = f->inv_q;
    double out = 0.0;
    for (int i = 0; i < 3; i++) {
        double g = f->g[i];
        double a1 = 1.0 / (1.0 + g * (g + k));
        double a2 = g * a1;
        double a3 = g * a2;
        double ic1 = f->ic1[i], ic2 = f->ic2[i];
        double v3 = source - ic2;
        double v1 = a1 * ic1 + a2 * v3;
        double v2 = ic2 + a2 * ic1 + a3 * v3;
        f->ic1[i] = 2.0 * v1 - ic1;
        f->ic2[i] = 2.0 * v2 - ic2;
        out += (v1 * k) * k_formant_amps[i];
    }
    return (float)out;
}

void bk_formant_osc_process(bk_formant_osc *f, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_formant_osc_tick(f);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_formant_osc_init((bk_formant_osc *)u, sr);
}
static void  g_reset(void *u) { bk_formant_osc_reset((bk_formant_osc *)u); }
static void  g_set(void *u, int p, float v) { bk_formant_osc_set_param((bk_formant_osc *)u, p, v); }
static float g_get(const void *u, int p) { return bk_formant_osc_get_param((const bk_formant_osc *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_formant_osc_process((bk_formant_osc *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_formant_osc_note_on((bk_formant_osc *)u, hz, vel); }

const bk_unit_class bk_formant_osc_class = {
    .id = "formant_osc",
    .name = "Formant Oscillator",
    .category = "oscillator",
    .description = "A saw shaped by three vowel formants so it sings ah, eh, ee, oh "
        "or oo. Modulate morph to make it talk.",
    .references = "V. Valimaki and A. Huovilainen, \"Antialiasing oscillators in "
        "subtractive synthesis\", IEEE Signal Processing Magazine 24(2), 2007. "
        "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_FORMANT_OSC_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_formant_osc),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
};
