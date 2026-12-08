/*
 * bk_plucked_string — see include/bekkr/plucked_string.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: all four → /100. Decay
 * d gives a loop gain of 0.95 + 0.049·d per round trip (pitch-relative,
 * so no sample-rate scaling). Damping and hardness set one-pole
 * coefficients voiced at 44.1 kHz (damping 0.95 → 0.10, hardness
 * 0.05 → 1) that are rescaled for other rates. MIDI velocity v → v/127.
 * The original drew noise from the C library's rand(); here a
 * per-instance xorshift generator feeds the same 2001-step grid.
 */
#include <string.h>

#include "dsp_rng.h"
#include "internal.h"
#include "voice_common.h"
#include "bekkr/plucked_string.h"

/* ── Karplus–Strong loop ──────────────────────────────────────────────
 *
 * One circular delay line of `period` samples closed by a one-pole
 * lowpass (damping), a loop gain and a first-order allpass for the
 * fractional part of the period (Jaffe & Smith). */

/* Longest loop at 44.1 kHz, in samples (lowest note ≈ 10.8 Hz). */
#define LOOP_LEN_REF 4096
/* Shortest loop in samples, at any rate. */
#define LOOP_MIN 4

/* Split an ideal (fractional) period into integer + allpass parts. The
 * integer part is ideal − 0.5 truncated, so frac stays in 0.5 .. 1.5,
 * keeping the allpass pole away from −1. */
static void loop_split(const bk_string_loop *l, double ideal, int *period, double *frac) {
    int p = (int)(ideal - 0.5);
    if (p < LOOP_MIN) p = LOOP_MIN;
    if (p > l->cap) p = l->cap;
    double f = ideal - (double)p;
    if (f < 0.0) f = 0.0;
    if (f > 1.5) f = 1.5;
    *period = p;
    *frac = f;
}

/* Damping lowpass + loop gain + tuning allpass on the sample `curr`
 * just read at the head. Returns the value to write back. */
static inline double loop_filter(bk_string_loop *l, double curr, double damp_coef, double gain) {
    l->lp += damp_coef * (curr - l->lp);
    double ap_in = l->lp * gain;
    double c = (1.0 - l->frac) / (1.0 + l->frac);
    double out = c * (ap_in - l->ap_y) + l->ap_x;
    l->ap_x = ap_in;
    l->ap_y = out;
    return out;
}

static inline void loop_write_advance(bk_string_loop *l, double v) {
    l->buf[l->pos] = (float)v;
    l->pos = (l->pos + 1) % l->period;
}

static const bk_param_info k_params[BK_PLUCKED_STRING_NUM_PARAMS] = {
    { "decay", "Decay", "",
      "Sustain: how long the string rings. Low values are short and "
      "muted, high values ring on.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "damping", "Damping", "",
      "How quickly the highs die away. 0 is bright and metallic, 1 dull "
      "and woody.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "excitation", "Excitation", "",
      "Pluck strength, multiplied by the note velocity. Sets the level.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.8f, 0, NULL },
    { "hardness", "Hardness", "",
      "Brightness of the pluck itself. Low is a soft, mallet-like thump; "
      "1 is a bright pick.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

size_t bk_plucked_string_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(LOOP_LEN_REF, sample_rate) * sizeof(float);
}

static void update_derived(bk_plucked_string *s, int param) {
    const int all = param < 0;
    double sr = s->sample_rate;
    s->loop_gain = 0.95 + (double)s->params[BK_PLUCKED_STRING_DECAY] * 0.049;
    /* Damping 0..1 → one-pole coefficient 0.95 (bright) .. 0.10 (dull)
     * at 44.1 kHz, rescaled so the cutoff holds at any rate. */
    if (all || param == BK_PLUCKED_STRING_DAMPING)
        s->damp_coef = bk_onepole_rescale(
            0.95 - (double)s->params[BK_PLUCKED_STRING_DAMPING] * 0.85, sr);
    if (all || param == BK_PLUCKED_STRING_HARDNESS)
        s->smooth_coef = bk_onepole_rescale(
            0.05 + (double)s->params[BK_PLUCKED_STRING_HARDNESS] * 0.95, sr);
}

bk_status bk_plucked_string_init(bk_plucked_string *s, float sample_rate,
                                 void *memory, size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_plucked_string_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    s->loop.buf = (float *)memory;
    s->loop.cap = bk_scale_len(LOOP_LEN_REF, sample_rate);
    for (int i = 0; i < BK_PLUCKED_STRING_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s, -1);
    bk_plucked_string_reset(s);
    return BK_OK;
}

void bk_plucked_string_reset(bk_plucked_string *s) {
    memset(s->loop.buf, 0, (size_t)s->loop.cap * sizeof(float));
    s->loop.pos = 0;
    s->loop.period = 0;
    s->loop.frac = 0.0;
    s->loop.lp = 0.0;
    s->loop.ap_x = 0.0;
    s->loop.ap_y = 0.0;
    s->rng = dsp_rng_seed(s->seed);
    s->note_freq = 0.0;
    s->velocity = 0.0;
    s->pending = 0;
}

void bk_plucked_string_seed(bk_plucked_string *s, uint32_t seed) {
    s->seed = seed;
    s->rng = dsp_rng_seed(seed);
}

void bk_plucked_string_set_param(bk_plucked_string *s, int param, float value) {
    if (param < 0 || param >= BK_PLUCKED_STRING_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s, param);
}

float bk_plucked_string_get_param(const bk_plucked_string *s, int param) {
    if (param < 0 || param >= BK_PLUCKED_STRING_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_plucked_string_note_on(bk_plucked_string *s, float frequency, float velocity) {
    if (!(frequency > 0.0f)) return;
    if (!(velocity >= 0.0f)) velocity = 0.0f;
    if (velocity > 1.0f) velocity = 1.0f;
    s->note_freq = frequency;
    s->velocity = velocity;
    s->pending = 1;
}

/* Fill one period with smoothed noise: the pluck. */
static void pluck(bk_plucked_string *s) {
    bk_string_loop *l = &s->loop;
    loop_split(l, s->sample_rate / s->note_freq, &l->period, &l->frac);
    l->ap_x = 0.0;
    l->ap_y = 0.0;
    double amp = (double)s->params[BK_PLUCKED_STRING_EXCITATION] * s->velocity;
    double k = s->smooth_coef;
    double prev = 0.0;
    for (int i = 0; i < l->period; i++) {
        double r = dsp_rng_bipolar(&s->rng);
        double v = prev + k * (r - prev);
        prev = v;
        l->buf[i] = (float)(v * amp);
    }
    l->pos = 0;
    l->lp = 0.0;
    s->pending = 0;
    s->quiet = 0;
}

float bk_plucked_string_tick(bk_plucked_string *s) {
    bk_string_loop *l = &s->loop;
    if (s->pending) pluck(s);
    if (l->period <= 0) return 0.0f;

    float curr = l->buf[l->pos];
    double out = loop_filter(l, curr, s->damp_coef, s->loop_gain);
    loop_write_advance(l, out);
    /* The whole loop passes the read point once per period. */
    s->quiet = voice_quiet_update(s->quiet, fabs((double)curr), l->period + 2);
    return curr;
}

void bk_plucked_string_process(bk_plucked_string *s, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_plucked_string_tick(s);
}

int bk_plucked_string_active(const bk_plucked_string *s) {
    return s->pending || (s->loop.period > 0 && s->quiet < s->loop.period + 2);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_plucked_string_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_plucked_string_init((bk_plucked_string *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_plucked_string_reset((bk_plucked_string *)u); }
static void  g_set(void *u, int p, float v) { bk_plucked_string_set_param((bk_plucked_string *)u, p, v); }
static float g_get(const void *u, int p) { return bk_plucked_string_get_param((const bk_plucked_string *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_plucked_string_process((bk_plucked_string *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    bk_plucked_string_note_on((bk_plucked_string *)u, hz, vel);
}
static void  g_seed(void *u, uint32_t seed) { bk_plucked_string_seed((bk_plucked_string *)u, seed); }

static int   g_active(const void *u) { return bk_plucked_string_active((const bk_plucked_string *)u); }

const bk_unit_class bk_plucked_string_class = {
    .id = "plucked_string",
    .name = "Plucked String",
    .category = "voice",
    .description = "Karplus-Strong plucked string: each note plucks a virtual string "
        "that rings out bright and mellows as it fades. Guitar, harp and koto-like "
        "tones from soft thumps to bright picks.",
    .references = "K. Karplus and A. Strong, \"Digital synthesis of plucked-string and "
        "drum timbres\", Computer Music Journal 7(2), 1983. D. A. Jaffe and J. O. "
        "Smith, \"Extensions of the Karplus-Strong plucked-string algorithm\", "
        "Computer Music Journal 7(2), 1983.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_PLUCKED_STRING_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_plucked_string),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .active = g_active,
    .seed = g_seed,
};
