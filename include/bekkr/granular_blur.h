/*
 * bk_granular_blur — continuous granular smear.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Grains constantly spawn from just behind the input, overlapping into
 * a temporal blur of the last fraction of a second: transients soften,
 * notes bleed into each other, and the sound turns into a soft, moving
 * haze. Amount couples grain size and density (short and sparse to long
 * and dense), smear randomizes each grain's read offset and pitch, and
 * feedback writes the blur back into the buffer for runaway smear. Not
 * clock-synced: this is a smear, not an echo. Mono in, mono out.
 *
 * Topology: 2 s ring buffer, write = tanh(input + wet · feedback). Up to
 * 16 Hann-windowed, Hermite-read grains, each starting at least one
 * grain length behind the write head; the sum is scaled by
 * 1/sqrt(density).
 *
 * Randomness: per-instance generator; bk_granular_blur_seed() makes a
 * run reproducible and reset rewinds to the last seed.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_granular_blur_memory_size() (about 350 KB at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_granular_blur_memory_size(48000.0f);
 *   bk_granular_blur b;
 *   bk_granular_blur_init(&b, 48000.0f, malloc(size), size);
 *   bk_granular_blur_process(&b, buf, buf, n);
 */
#ifndef BEKKR_GRANULAR_BLUR_H
#define BEKKR_GRANULAR_BLUR_H

#include "bekkr/granular.h"  /* bk_granular_grain */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_granular_blur_param {
    BK_GRANULAR_BLUR_AMOUNT = 0,  /* 0 .. 1, default 0.5: grain size + density */
    BK_GRANULAR_BLUR_SMEAR,       /* 0 .. 1, default 0.4: random offset + pitch */
    BK_GRANULAR_BLUR_PITCH,       /* st, -24 .. 24, default 0 */
    BK_GRANULAR_BLUR_FEEDBACK,    /* 0 .. 1, default 0.2 */
    BK_GRANULAR_BLUR_MIX,         /* 0 .. 1 (dry .. wet), default 0.6 */
    BK_GRANULAR_BLUR_NUM_PARAMS
} bk_granular_blur_param;

typedef struct bk_granular_blur {
    float  params[BK_GRANULAR_BLUR_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double base_ratio;
    int    size_samples;
    double density;
    int    spawn_interval;
    int    max_pos_jit;
    double max_pitch_jit;  /* semitones */
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    int    clock;
    bk_granular_grain grains[BK_GRANULAR_NUM_GRAINS];
    uint32_t seed, rng;
} bk_granular_blur;

size_t bk_granular_blur_memory_size(float sample_rate);
bk_status bk_granular_blur_init(bk_granular_blur *b, float sample_rate, void *memory,
                                size_t memory_size);
void  bk_granular_blur_reset(bk_granular_blur *b);
/* Seed the grain randomness: the sequence restarts from `seed` now and
 * at every reset. 0 selects the default seed. */
void  bk_granular_blur_seed(bk_granular_blur *b, uint32_t seed);
void  bk_granular_blur_set_param(bk_granular_blur *b, int param, float value);
float bk_granular_blur_get_param(const bk_granular_blur *b, int param);
float bk_granular_blur_tick(bk_granular_blur *b, float in);
void  bk_granular_blur_process(bk_granular_blur *b, const float *in, float *out, int frames);

extern const bk_unit_class bk_granular_blur_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_GRANULAR_BLUR_H */
