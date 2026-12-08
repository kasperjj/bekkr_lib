/*
 * bk_room — see include/bekkr/room.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Lengths below are in samples at 44.1 kHz and are rescaled at init.
 * Param mappings (voiced at 44.1 kHz):
 *   size    0..1 → read tap at 0.3 .. 1.0 × each line's length.
 *   decay   0..1 → loop gain 0 .. 0.94 (just short of self-resonance).
 *   damping 0..1 → damping lowpass cutoff 12 kHz .. 800 Hz (log).
 */
#include <string.h>

#include "dsp_delay.h"
#include "bekkr/room.h"

static const int k_dly_len[4] = { 1487, 2237, 2903, 3697 };
static const int k_diff_len[2] = { 128, 256 };
static const double k_diff_g[2] = { 0.7, 0.625 };
static const int k_h4[4][4] = {
    { 1,  1,  1,  1 },
    { 1, -1,  1, -1 },
    { 1,  1, -1, -1 },
    { 1, -1, -1,  1 },
};
#define H4_NORM 0.5  /* 1/√4 */

static const bk_param_info k_params[BK_ROOM_NUM_PARAMS] = {
    { "size", "Size", "",
      "Room size, from a tight booth to a small hall. Larger rooms push "
      "the first reflections later.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "decay", "Decay", "",
      "Tail length, from a dry slapback to a lingering small hall.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "damping", "Damping", "",
      "How quickly highs die away in the tail. Higher sounds darker and "
      "further away.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is room only. Modulate it to "
      "swell the room in and out.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.25f, 0, NULL },
};

size_t bk_room_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t total = 0;
    for (int i = 0; i < 4; i++)
        total += bk_align16((size_t)bk_scale_len(k_dly_len[i], sample_rate) * sizeof(float));
    for (int i = 0; i < 2; i++)
        total += bk_align16((size_t)bk_scale_len(k_diff_len[i], sample_rate) * sizeof(float));
    return total;
}

static void update_derived(bk_room *rm, int param) {
    rm->decay = (double)rm->params[BK_ROOM_DECAY] * 0.94;
    rm->size_factor = 0.3 + (double)rm->params[BK_ROOM_SIZE] * 0.7;
    if (param < 0 || param == BK_ROOM_DAMPING) {
        double cutoff = 12000.0 * pow(800.0 / 12000.0, (double)rm->params[BK_ROOM_DAMPING]);
        rm->damp_alpha = exp(-BK_TWO_PI * cutoff / rm->sample_rate);
    }
}

bk_status bk_room_init(bk_room *rm, float sample_rate, void *memory, size_t memory_size) {
    if (!rm || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_room_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(rm, 0, sizeof(*rm));
    rm->sample_rate = sample_rate;

    bk_arena arena = { (unsigned char *)memory, memory_size };
    for (int i = 0; i < 4; i++) {
        int len = bk_scale_len(k_dly_len[i], sample_rate);
        dsp_line_init(&rm->dly[i], (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)),
                      len);
    }
    for (int i = 0; i < 2; i++) {
        int len = bk_scale_len(k_diff_len[i], sample_rate);
        dsp_line_init(&rm->diff[i], (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)),
                      len);
    }

    for (int i = 0; i < BK_ROOM_NUM_PARAMS; i++) rm->params[i] = k_params[i].def;
    update_derived(rm, -1);
    bk_room_reset(rm);
    return BK_OK;
}

void bk_room_reset(bk_room *rm) {
    for (int i = 0; i < 4; i++) {
        dsp_line_clear(&rm->dly[i]);
        rm->damp[i] = 0.0;
    }
    for (int i = 0; i < 2; i++) {
        dsp_line_clear(&rm->diff[i]);
    }
}

void bk_room_set_param(bk_room *rm, int param, float value) {
    if (param < 0 || param >= BK_ROOM_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == rm->params[param]) return;
    rm->params[param] = v;
    update_derived(rm, param);
}

float bk_room_get_param(const bk_room *rm, int param) {
    if (param < 0 || param >= BK_ROOM_NUM_PARAMS) return 0.0f;
    return rm->params[param];
}

float bk_room_tick(bk_room *rm, float input) {
    double dry = (double)input;
    double x = dsp_line_ap(&rm->diff[0], dry, k_diff_g[0]);
    x = dsp_line_ap(&rm->diff[1], x, k_diff_g[1]);

    double damped[4];
    for (int i = 0; i < 4; i++) {
        int len = rm->dly[i].len;
        double d = (double)len * rm->size_factor;
        if (d > (double)(len - 2)) d = (double)(len - 2);
        if (d < 1.0) d = 1.0;
        double tap = dsp_line_read(&rm->dly[i], d);
        rm->damp[i] = rm->damp_alpha * rm->damp[i] + (1.0 - rm->damp_alpha) * tap;
        damped[i] = rm->damp[i];
    }

    double mixed[4];
    for (int i = 0; i < 4; i++) {
        double s = 0.0;
        for (int j = 0; j < 4; j++) s += (double)k_h4[i][j] * damped[j];
        mixed[i] = s * H4_NORM;
    }

    for (int i = 0; i < 4; i++) dsp_line_push(&rm->dly[i], x + mixed[i] * rm->decay);

    double wet = (damped[0] + damped[1] + damped[2] + damped[3]) * 0.5;
    double mix = rm->params[BK_ROOM_MIX];
    return (float)((1.0 - mix) * dry + mix * wet);
}

void bk_room_process(bk_room *rm, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_room_tick(rm, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_room_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_room_init((bk_room *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_room_reset((bk_room *)u); }
static void  g_set(void *u, int p, float v) { bk_room_set_param((bk_room *)u, p, v); }
static float g_get(const void *u, int p) { return bk_room_get_param((const bk_room *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_room_process((bk_room *)u, in[0], out[0], n);
}

const bk_unit_class bk_room_class = {
    .id = "room",
    .name = "Room Reverb",
    .category = "reverb",
    .description = "A small room around a single voice: keeps the dry punch up front "
        "with a short, diffuse tail behind it. Mono in, mono out.",
    .references = "J.-M. Jot and A. Chaigne, \"Digital delay networks for designing "
        "artificial reverberators\", 90th AES Convention, 1991. "
        "M. R. Schroeder, \"Natural Sounding Artificial Reverberation\", "
        "J. Audio Eng. Soc. 10(3), 1962.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_ROOM_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_room),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
