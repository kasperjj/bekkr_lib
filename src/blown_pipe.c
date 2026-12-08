/*
 * bk_blown_pipe — see include/bekkr/blown_pipe.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: breath, embouchure and
 * damping → /100. Embouchure e sets the jet sharpness 0.4 + 4·e.
 * Damping sets a one-pole coefficient voiced at 44.1 kHz (0.95 → 0.10),
 * rescaled for other rates. The original drew breath noise from the C
 * library's rand(); here a per-instance xorshift generator feeds the
 * same 2001-step grid. The 0.1 output scale is part of the voicing and
 * is kept.
 *
 * Two deviations, both because the original misbehaves on held notes:
 *  - The jet's small-signal gain (0.24 · sharpness) on top of the 0.999
 *    loop gain makes every loop mode unstable, DC included. In the
 *    original the tube drifted onto a DC offset of up to ±400 (±40 at
 *    the output) within seconds, faster at high pitches, choking the
 *    tone. A 1 Hz DC blocker on the loop write-back removes the DC
 *    mode; it detunes by under 5 cents at 55 Hz and ~1 cent at 220 Hz.
 *  - The original relied on the engine's master brick-wall limiter:
 *    even without DC the output reaches peaks of 5 .. 30. That limiter
 *    (see voices_shared.h) now sits on this unit's output; below 0.99
 *    it is transparent.
 */
#include <string.h>

#include "voices_shared.h"
#include "bekkr/blown_pipe.h"

#define LOOP_GAIN   0.999
#define OUTPUT_GAIN 0.10f

static const bk_param_info k_params[BK_BLOWN_PIPE_NUM_PARAMS] = {
    { "breath", "Breath", "",
      "Blowing pressure: more is louder, noisier and more likely to "
      "overblow.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "embouchure", "Embouchure", "",
      "Sharpness of the reed or air jet. Low is soft and flute-like, high "
      "is reedy and brassy.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
    { "damping", "Damping", "",
      "How quickly the highs die away in the tube. 0 is bright, 1 dark "
      "and hollow.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

size_t bk_blown_pipe_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return bkv_loop_bytes(sample_rate);
}

static void update_derived(bk_blown_pipe *p) {
    p->damp_coef = bkv_damp_coef(p->params[BK_BLOWN_PIPE_DAMPING], p->sample_rate);
    p->sharpness = 0.4 + (double)p->params[BK_BLOWN_PIPE_EMBOUCHURE] * 4.0;
}

bk_status bk_blown_pipe_init(bk_blown_pipe *p, float sample_rate,
                             void *memory, size_t memory_size) {
    if (!p || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_blown_pipe_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(p, 0, sizeof(*p));
    p->sample_rate = sample_rate;
    p->loop.buf = (float *)memory;
    p->loop.cap = bk_scale_len(BKV_LOOP_LEN_REF, sample_rate);
    for (int i = 0; i < BK_BLOWN_PIPE_NUM_PARAMS; i++) p->params[i] = k_params[i].def;
    p->dc_coef = exp(-BK_TWO_PI * 1.0 / sample_rate);   /* 1 Hz */
    p->lim_atk = bk_onepole_rescale(BKV_LIMIT_ATK_REF, sample_rate);
    p->lim_rel = bk_onepole_rescale(BKV_LIMIT_REL_REF, sample_rate);
    update_derived(p);
    bk_blown_pipe_reset(p);
    return BK_OK;
}

void bk_blown_pipe_reset(bk_blown_pipe *p) {
    memset(p->loop.buf, 0, (size_t)p->loop.cap * sizeof(float));
    p->loop.pos = 0;
    p->loop.period = 0;
    p->loop.frac = 0.0;
    bkv_loop_clear_filters(&p->loop);
    p->rng = BKV_SEED;
    p->note_freq = 0.0;
    p->pending = 0;
    p->active = 0;
    p->dc_x = 0.0;
    p->dc_y = 0.0;
    p->lim_gain = 1.0;
}

void bk_blown_pipe_set_param(bk_blown_pipe *p, int param, float value) {
    if (param < 0 || param >= BK_BLOWN_PIPE_NUM_PARAMS) return;
    p->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(p);
}

float bk_blown_pipe_get_param(const bk_blown_pipe *p, int param) {
    if (param < 0 || param >= BK_BLOWN_PIPE_NUM_PARAMS) return 0.0f;
    return p->params[param];
}

void bk_blown_pipe_note_on(bk_blown_pipe *p, float frequency, float velocity) {
    (void)velocity;
    if (!(frequency > 0.0f)) return;
    p->note_freq = frequency;
    p->pending = 1;
    p->active = 1;
}

void bk_blown_pipe_note_off(bk_blown_pipe *p) {
    p->active = 0;
}

float bk_blown_pipe_tick(bk_blown_pipe *p) {
    bk_string_loop *l = &p->loop;
    if (p->pending && p->note_freq > 0.0) {
        bkv_loop_split(l, p->sample_rate / p->note_freq, &l->period, &l->frac);
        memset(l->buf, 0, (size_t)l->period * sizeof(float));
        l->pos = 0;
        bkv_loop_clear_filters(l);
        p->dc_x = 0.0;
        p->dc_y = 0.0;
        p->pending = 0;
    }
    if (l->period <= 0) return 0.0f;

    float curr = l->buf[l->pos];
    double out = bkv_loop_filter(l, curr, p->damp_coef, LOOP_GAIN);

    if (p->active) {
        /* Jet: AC-only breath turbulence plus tube feedback, through
         * the reed/jet nonlinearity. */
        double pressure = p->params[BK_BLOWN_PIPE_BREATH];
        double noise = bkv_white(&p->rng);
        double drive = noise * pressure * 0.7 + (double)curr * 0.6;
        out += tanh(drive * p->sharpness) * 0.4;
    }

    /* DC blocker on the write-back (not in the original, see above). */
    double y = out - p->dc_x + p->dc_coef * p->dc_y;
    p->dc_x = out;
    p->dc_y = y;
    bkv_loop_write_advance(l, y);
    return (float)bkv_limit((double)(curr * OUTPUT_GAIN), &p->lim_gain, p->lim_atk, p->lim_rel);
}

void bk_blown_pipe_process(bk_blown_pipe *p, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_blown_pipe_tick(p);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    return bk_blown_pipe_init((bk_blown_pipe *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_blown_pipe_reset((bk_blown_pipe *)u); }
static void  g_set(void *u, int p, float v) { bk_blown_pipe_set_param((bk_blown_pipe *)u, p, v); }
static float g_get(const void *u, int p) { return bk_blown_pipe_get_param((const bk_blown_pipe *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_blown_pipe_process((bk_blown_pipe *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_blown_pipe_note_on((bk_blown_pipe *)u, hz, vel); }
static void  g_note_off(void *u) { bk_blown_pipe_note_off((bk_blown_pipe *)u); }

const bk_unit_class bk_blown_pipe_class = {
    .id = "blown_pipe",
    .name = "Blown Pipe",
    .category = "voice",
    .description = "Wind-instrument model: breath noise through a reed-like "
        "nonlinearity drives a resonant tube, from breathy flute to reedy clarinet "
        "and brass tones. Sustains while the note is held.",
    .references = "D. A. Jaffe and J. O. Smith, \"Extensions of the Karplus-Strong "
        "plucked-string algorithm\", Computer Music Journal 7(2), 1983.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_BLOWN_PIPE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_blown_pipe),
    .memory_size = bk_blown_pipe_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
};
