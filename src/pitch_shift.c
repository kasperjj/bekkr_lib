/*
 * bk_pitch_shift — see include/bekkr/pitch_shift.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: shift −24..24 semitones (already a real
 * unit; now continuous), grain 0..100 → 220 + grain·38.76 samples at
 * 44.1 kHz (5 to 93 ms, now set in seconds and rounded to whole
 * samples), mix and feedback 0..100 → 0..1.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/pitch_shift.h"

#define BUF_LEN_REF   16384  /* samples at 44.1 kHz */
#define MAX_GRAIN_REF 4096
#define MIN_GRAIN     32

static const bk_param_info k_params[BK_PITCH_SHIFT_NUM_PARAMS] = {
    { "shift", "Shift", "st",
      "Pitch change in semitones: 12 is an octave up, 7 a fifth, -12 an "
      "octave down.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 24.0f, 12.0f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/shifted balance. 0.5 layers the shifted voice with the "
      "original for an instant harmony.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "grain", "Grain", "s",
      "Grain length. Short grains are grittier and react faster; long "
      "grains are smoother but lag and smear transients.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.005f, 0.093f, 0.0709f, 0, NULL },
    { "feedback", "Feedback", "",
      "Sends the shifted output back in to be shifted again: spiralling "
      "staircases of octaves or fifths, rising or falling with the "
      "shift.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_pitch_shift *p, int param) {
    if (param < 0 || param == BK_PITCH_SHIFT_SHIFT)
        p->rate = pow(2.0, (double)p->params[BK_PITCH_SHIFT_SHIFT] / 12.0);
    int g = (int)((double)p->params[BK_PITCH_SHIFT_GRAIN] * p->sample_rate + 0.5);
    if (g < MIN_GRAIN) g = MIN_GRAIN;
    if (g > p->max_grain) g = p->max_grain;
    p->grain_len = g;
    /* Restart far enough behind the write head that the grain has
     * valid audio ahead of it. */
    int off = (int)(p->rate * (double)g);
    if (off >= p->buf_len) off = p->buf_len - 1;
    if (off < g) off = g;
    p->start_offset = off;
}

size_t bk_pitch_shift_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return bk_align16((size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float));
}

bk_status bk_pitch_shift_init(bk_pitch_shift *p, float sample_rate, void *memory,
                              size_t memory_size) {
    if (!p || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_pitch_shift_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(p, 0, sizeof(*p));
    p->sample_rate = sample_rate;
    p->buf = (float *)memory;
    p->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    p->max_grain = bk_scale_len(MAX_GRAIN_REF, sample_rate);
    for (int i = 0; i < BK_PITCH_SHIFT_NUM_PARAMS; i++) p->params[i] = k_params[i].def;
    update_derived(p, -1);
    bk_pitch_shift_reset(p);
    return BK_OK;
}

void bk_pitch_shift_reset(bk_pitch_shift *p) {
    memset(p->buf, 0, (size_t)p->buf_len * sizeof(float));
    p->write = 0;
    p->read_pos[0] = p->read_pos[1] = 0.0;
    p->phase[0] = 0.0;
    p->phase[1] = 0.5;
    p->fb = 0.0;
}

void bk_pitch_shift_set_param(bk_pitch_shift *p, int param, float value) {
    if (param < 0 || param >= BK_PITCH_SHIFT_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == p->params[param]) return;
    p->params[param] = v;
    update_derived(p, param);
}

float bk_pitch_shift_get_param(const bk_pitch_shift *p, int param) {
    if (param < 0 || param >= BK_PITCH_SHIFT_NUM_PARAMS) return 0.0f;
    return p->params[param];
}

float bk_pitch_shift_tick(bk_pitch_shift *p, float input) {
    const int len = p->buf_len;

    /* Input plus feedback, hard-limited so the loop can't run away. */
    double w = (double)input + (double)p->params[BK_PITCH_SHIFT_FEEDBACK] * p->fb;
    if (w > 1.0) w = 1.0;
    if (w < -1.0) w = -1.0;
    p->buf[p->write] = (float)w;
    if (++p->write >= len) p->write = 0;

    double shifted = 0.0;
    for (int g = 0; g < 2; g++) {
        /* Two Hann windows half a cycle apart sum to exactly one. */
        double win = 0.5 * (1.0 - cos(BK_TWO_PI * p->phase[g]));

        double rp = p->read_pos[g];
        while (rp >= (double)len) rp -= (double)len;
        while (rp < 0.0) rp += (double)len;
        int i0 = (int)rp;
        double frac = rp - (double)i0;
        int im1 = (i0 - 1 + len) % len;
        int ip1 = (i0 + 1) % len;
        int ip2 = (i0 + 2) % len;
        double y0 = p->buf[im1], y1 = p->buf[i0], y2 = p->buf[ip1], y3 = p->buf[ip2];
        double a0 = -0.5 * y0 + 1.5 * y1 - 1.5 * y2 + 0.5 * y3;
        double a1 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
        double a2 = -0.5 * y0 + 0.5 * y2;
        shifted += (((a0 * frac + a1) * frac + a2) * frac + y1) * win;

        /* The stored position is left unwrapped, as in the original; it
         * is wrapped on every read. */
        p->read_pos[g] += p->rate;
        p->phase[g] += 1.0 / (double)p->grain_len;
        if (p->phase[g] >= 1.0) {
            p->phase[g] -= 1.0;
            double rs = (double)p->write - (double)p->start_offset;
            while (rs < 0.0) rs += (double)len;
            p->read_pos[g] = rs;
        }
    }
    p->fb = shifted;

    double mix = p->params[BK_PITCH_SHIFT_MIX];
    return (float)((double)input * (1.0 - mix) + shifted * mix);
}

void bk_pitch_shift_process(bk_pitch_shift *p, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_pitch_shift_tick(p, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_pitch_shift_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_pitch_shift_init((bk_pitch_shift *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_pitch_shift_reset((bk_pitch_shift *)u); }
static void  g_set(void *u, int p, float v) { bk_pitch_shift_set_param((bk_pitch_shift *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_pitch_shift_get_param((const bk_pitch_shift *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_pitch_shift_process((bk_pitch_shift *)u, in[0], out[0], n);
}

const bk_unit_class bk_pitch_shift_class = {
    .id = "pitch_shift",
    .name = "Pitch Shifter",
    .category = "pitch",
    .description = "Granular pitch shifter, up to two octaves either way. Layer "
        "instant harmonies, or add feedback for spiralling shimmer.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_PITCH_SHIFT_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_pitch_shift),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
