/*
 * bk_hall — see include/bekkr/hall.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Lengths below are in samples at 44.1 kHz and are rescaled at init.
 * Param mappings (voiced at 44.1 kHz):
 *   decay   0..1 → loop gain 0 .. 0.95 (the Hadamard mix is lossless,
 *           so the network stays stable right up to 1).
 *   size    0..1 → read tap at 0.4 .. 1.0 × each line's length.
 *   damping 0..1 → damping lowpass cutoff 12 kHz .. 800 Hz (log).
 */
#include <string.h>

#include "dsp_delay.h"
#include "bekkr/hall.h"

/* Mutually prime line lengths, about 41..119 ms. */
static const int k_dly_len[BK_HALL_LINES] = {
    1789, 2179, 2557, 3037, 3499, 4001, 4621, 5237
};
static const int k_diff_len[3] = { 211, 397, 587 };
static const double k_diff_g[3] = { 0.7, 0.7, 0.625 };
#define LFO_DEPTH 3.0   /* samples at 44.1 kHz */
#define LFO_HZ    0.13

/* Order-8 Hadamard matrix; times 1/√8 it is orthonormal. */
static const int k_h8[8][8] = {
    { +1, +1, +1, +1, +1, +1, +1, +1 },
    { +1, -1, +1, -1, +1, -1, +1, -1 },
    { +1, +1, -1, -1, +1, +1, -1, -1 },
    { +1, -1, -1, +1, +1, -1, -1, +1 },
    { +1, +1, +1, +1, -1, -1, -1, -1 },
    { +1, -1, +1, -1, -1, +1, -1, +1 },
    { +1, +1, -1, -1, -1, -1, +1, +1 },
    { +1, -1, -1, +1, -1, +1, +1, -1 }
};
/* Output mixes: two distinct rows of H8 for decorrelated L/R. */
static const int k_mix_l[8] = { +1, +1, -1, -1, +1, +1, -1, -1 };
static const int k_mix_r[8] = { +1, -1, +1, -1, +1, -1, +1, -1 };
#define H_NORM 0.3535533905932738  /* 1/√8 */

static const bk_param_info k_params[BK_HALL_NUM_PARAMS] = {
    { "decay", "Decay", "",
      "Tail length, from a short ambience to a long, even wash.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "size", "Size", "",
      "Room size, from a tight chamber to a full hall. Modulating it bends "
      "the pitch of the tail, tape-style.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "damping", "Damping", "",
      "How quickly highs die away inside the tail. High values sound warm "
      "and distant, low values bright and airy.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is reverb only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

size_t bk_hall_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t total = 0;
    for (int i = 0; i < BK_HALL_LINES; i++)
        total += bk_align16((size_t)bk_scale_len(k_dly_len[i], sample_rate) * sizeof(float));
    for (int i = 0; i < 3; i++)
        total += bk_align16((size_t)bk_scale_len(k_diff_len[i], sample_rate) * sizeof(float));
    return total;
}

static void update_derived(bk_hall *h, int param) {
    h->decay = (double)h->params[BK_HALL_DECAY] * 0.95;
    h->size_factor = 0.4 + (double)h->params[BK_HALL_SIZE] * 0.6;
    if (param < 0 || param == BK_HALL_DAMPING) {
        double cutoff = 12000.0 * pow(800.0 / 12000.0, (double)h->params[BK_HALL_DAMPING]);
        h->damp_alpha = exp(-BK_TWO_PI * cutoff / h->sample_rate);
    }
}

bk_status bk_hall_init(bk_hall *h, float sample_rate, void *memory, size_t memory_size) {
    if (!h || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_hall_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(h, 0, sizeof(*h));
    h->sample_rate = sample_rate;

    bk_arena arena = { (unsigned char *)memory, memory_size };
    for (int i = 0; i < BK_HALL_LINES; i++) {
        int len = bk_scale_len(k_dly_len[i], sample_rate);
        dsp_line_init(&h->dly[i], (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)),
                      len);
    }
    for (int i = 0; i < 3; i++) {
        int len = bk_scale_len(k_diff_len[i], sample_rate);
        dsp_line_init(&h->diff[i], (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)),
                      len);
    }
    h->lfo_depth = LFO_DEPTH * (double)sample_rate / BK_REF_RATE;
    h->lfo_inc = LFO_HZ / (double)sample_rate;

    for (int i = 0; i < BK_HALL_NUM_PARAMS; i++) h->params[i] = k_params[i].def;
    update_derived(h, -1);
    bk_hall_reset(h);
    return BK_OK;
}

void bk_hall_reset(bk_hall *h) {
    for (int i = 0; i < BK_HALL_LINES; i++) {
        dsp_line_clear(&h->dly[i]);
        h->damp[i] = 0.0;
    }
    for (int i = 0; i < 3; i++) dsp_line_clear(&h->diff[i]);
    h->lfo_phase = 0.0;
}

void bk_hall_set_param(bk_hall *h, int param, float value) {
    if (param < 0 || param >= BK_HALL_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == h->params[param]) return;
    h->params[param] = v;
    update_derived(h, param);
}

float bk_hall_get_param(const bk_hall *h, int param) {
    if (param < 0 || param >= BK_HALL_NUM_PARAMS) return 0.0f;
    return h->params[param];
}

void bk_hall_tick(bk_hall *h, float *l, float *r) {
    double dry_l = (double)*l, dry_r = (double)*r;
    double x = (dry_l + dry_r) * 0.5;

    for (int i = 0; i < 3; i++)
        x = dsp_line_ap(&h->diff[i], x, k_diff_g[i]);

    /* Slow drift on three read taps at incommensurate rates. */
    double tap_mod[3];
    double ph = h->lfo_phase;
    tap_mod[0] = sin(BK_TWO_PI * ph) * h->lfo_depth;
    tap_mod[1] = sin(BK_TWO_PI * (ph * 1.31 + 0.33)) * h->lfo_depth;
    tap_mod[2] = sin(BK_TWO_PI * (ph * 1.73 + 0.61)) * h->lfo_depth;
    h->lfo_phase += h->lfo_inc;
    if (h->lfo_phase >= 1.0) h->lfo_phase -= 1.0;

    double damped[BK_HALL_LINES];
    for (int i = 0; i < BK_HALL_LINES; i++) {
        int len = h->dly[i].len;
        double d = (double)len * h->size_factor;
        if (i < 3) d += tap_mod[i];
        if (d > (double)(len - 2)) d = (double)(len - 2);
        if (d < 1.0) d = 1.0;
        double tap = dsp_line_read(&h->dly[i], d);
        h->damp[i] = h->damp_alpha * h->damp[i] + (1.0 - h->damp_alpha) * tap;
        damped[i] = h->damp[i];
    }

    double mixed[BK_HALL_LINES];
    for (int i = 0; i < BK_HALL_LINES; i++) {
        double s = 0.0;
        for (int j = 0; j < BK_HALL_LINES; j++) s += (double)k_h8[i][j] * damped[j];
        mixed[i] = s * H_NORM;
    }

    for (int i = 0; i < BK_HALL_LINES; i++) dsp_line_push(&h->dly[i], x + mixed[i] * h->decay);

    double out_l = 0.0, out_r = 0.0;
    for (int i = 0; i < BK_HALL_LINES; i++) {
        out_l += (double)k_mix_l[i] * damped[i];
        out_r += (double)k_mix_r[i] * damped[i];
    }
    out_l *= H_NORM;
    out_r *= H_NORM;

    double mix = h->params[BK_HALL_MIX];
    *l = (float)((1.0 - mix) * dry_l + mix * out_l);
    *r = (float)((1.0 - mix) * dry_r + mix * out_r);
}

void bk_hall_process(bk_hall *h, const float *in_l, const float *in_r,
                     float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_hall_tick(h, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_hall_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_hall_init((bk_hall *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_hall_reset((bk_hall *)u); }
static void  g_set(void *u, int p, float v) { bk_hall_set_param((bk_hall *)u, p, v); }
static float g_get(const void *u, int p) { return bk_hall_get_param((const bk_hall *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_hall_process((bk_hall *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_hall_class = {
    .id = "hall",
    .name = "Hall Reverb",
    .category = "reverb",
    .description = "A big, smooth concert-hall wash that blooms gradually and decays "
        "evenly, sitting behind the mix as one coherent space. Size runs from a tight "
        "chamber to a full hall.",
    .references = "J.-M. Jot and A. Chaigne, \"Digital delay networks for designing "
        "artificial reverberators\", 90th AES Convention, 1991. "
        "M. R. Schroeder, \"Natural Sounding Artificial Reverberation\", "
        "J. Audio Eng. Soc. 10(3), 1962.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_HALL_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_hall),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
