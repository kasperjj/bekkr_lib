/*
 * bk_bowed_string — see include/bekkr/bowed_string.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: pressure, position and
 * damping → /100; bend b (−100..100) → 0.12·b semitones. Damping sets
 * a one-pole coefficient voiced at 44.1 kHz (0.95 → 0.10), rescaled for
 * other rates. Quirk kept: at position 0 the friction lands on the
 * sample about to be overwritten by the loop, so it has no effect.
 *
 * Deviation: the original relied on the engine's master brick-wall
 * limiter, as the string can reach ±15 on long low notes. The same
 * limiter (see voices_shared.h) now sits on this unit's output; below
 * 0.99 the output is the original's sample for sample.
 */
#include <string.h>

#include "voices_shared.h"
#include "bekkr/bowed_string.h"

#define LOOP_GAIN 0.999   /* fixed long resonance */
#define BOW_VELOCITY 0.5

static const bk_param_info k_params[BK_BOWED_STRING_NUM_PARAMS] = {
    { "pressure", "Pressure", "",
      "Bow force. Low is soft and airy, high is gritty and insistent.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "position", "Position", "",
      "Where the bow touches the string, as a fraction of its length. "
      "Shifts which harmonics are emphasised.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "damping", "Damping", "",
      "How quickly the highs die away. 0 is bright and scratchy, 1 dark "
      "and muted.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones, tracked continuously. Modulate it for "
      "vibrato or slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

size_t bk_bowed_string_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return bkv_loop_bytes(sample_rate);
}

static void update_derived(bk_bowed_string *s) {
    s->damp_coef = bkv_damp_coef(s->params[BK_BOWED_STRING_DAMPING], s->sample_rate);
    s->bend_mult = bkv_semitones(s->params[BK_BOWED_STRING_BEND]);
}

bk_status bk_bowed_string_init(bk_bowed_string *s, float sample_rate,
                               void *memory, size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_bowed_string_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    s->loop.buf = (float *)memory;
    s->loop.cap = bk_scale_len(BKV_LOOP_LEN_REF, sample_rate);
    for (int i = 0; i < BK_BOWED_STRING_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    s->lim_atk = bk_onepole_rescale(BKV_LIMIT_ATK_REF, sample_rate);
    s->lim_rel = bk_onepole_rescale(BKV_LIMIT_REL_REF, sample_rate);
    update_derived(s);
    bk_bowed_string_reset(s);
    return BK_OK;
}

void bk_bowed_string_reset(bk_bowed_string *s) {
    memset(s->loop.buf, 0, (size_t)s->loop.cap * sizeof(float));
    s->loop.pos = 0;
    s->loop.period = 0;
    s->loop.frac = 0.0;
    bkv_loop_clear_filters(&s->loop);
    s->note_freq = 0.0;
    s->pending = 0;
    s->active = 0;
    s->lim_gain = 1.0;
}

void bk_bowed_string_set_param(bk_bowed_string *s, int param, float value) {
    if (param < 0 || param >= BK_BOWED_STRING_NUM_PARAMS) return;
    s->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(s);
}

float bk_bowed_string_get_param(const bk_bowed_string *s, int param) {
    if (param < 0 || param >= BK_BOWED_STRING_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_bowed_string_note_on(bk_bowed_string *s, float frequency, float velocity) {
    (void)velocity;
    if (!(frequency > 0.0f)) return;
    s->note_freq = frequency;
    s->pending = 1;
    s->active = 1;
}

void bk_bowed_string_note_off(bk_bowed_string *s) {
    s->active = 0;
}

float bk_bowed_string_tick(bk_bowed_string *s) {
    bk_string_loop *l = &s->loop;

    /* Period from the note and the live bend, every sample: the bow
     * re-excites the new length within a few milliseconds. */
    int period = 0;
    double frac = 0.0;
    if (s->note_freq > 0.0)
        bkv_loop_split(l, s->sample_rate / (s->note_freq * s->bend_mult), &period, &frac);

    if (s->pending && period > 0) {
        l->period = period;
        l->frac = frac;
        memset(l->buf, 0, (size_t)period * sizeof(float));
        l->pos = 0;
        bkv_loop_clear_filters(l);
        s->pending = 0;
    } else if (period > 0 && (period != l->period || frac != l->frac)) {
        /* Retune in place; wrap the head if the loop shrank. */
        l->period = period;
        l->frac = frac;
        if (l->pos >= period) l->pos %= period;
    }
    if (l->period <= 0) return 0.0f;

    float curr = l->buf[l->pos];
    double out = bkv_loop_filter(l, curr, s->damp_coef, LOOP_GAIN);

    if (s->active) {
        /* Slip-stick: force × velocity difference × bell curve. */
        double diff = BOW_VELOCITY - (double)curr;
        double force = s->params[BK_BOWED_STRING_PRESSURE];
        double friction = diff * force * exp(-fabs(diff) * 5.0);
        int offset = (int)((double)s->params[BK_BOWED_STRING_POSITION]
                           * (double)(l->period - 1));
        int at = (l->pos + offset) % l->period;
        l->buf[at] += (float)friction;
    }

    bkv_loop_write_advance(l, out);
    return (float)bkv_limit(curr, &s->lim_gain, s->lim_atk, s->lim_rel);
}

void bk_bowed_string_process(bk_bowed_string *s, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_bowed_string_tick(s);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    return bk_bowed_string_init((bk_bowed_string *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_bowed_string_reset((bk_bowed_string *)u); }
static void  g_set(void *u, int p, float v) { bk_bowed_string_set_param((bk_bowed_string *)u, p, v); }
static float g_get(const void *u, int p) { return bk_bowed_string_get_param((const bk_bowed_string *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_bowed_string_process((bk_bowed_string *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_bowed_string_note_on((bk_bowed_string *)u, hz, vel); }
static void  g_note_off(void *u) { bk_bowed_string_note_off((bk_bowed_string *)u); }

const bk_unit_class bk_bowed_string_class = {
    .id = "bowed_string",
    .name = "Bowed String",
    .category = "voice",
    .description = "Bowed-string model: a string kept sounding by slip-stick friction "
        "while the note is held, for cello and fiddle-like sustained tones. Bend "
        "tracks live, so vibrato sounds natural.",
    .references = "D. A. Jaffe and J. O. Smith, \"Extensions of the Karplus-Strong "
        "plucked-string algorithm\", Computer Music Journal 7(2), 1983.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_BOWED_STRING_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_bowed_string),
    .memory_size = bk_bowed_string_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
};
