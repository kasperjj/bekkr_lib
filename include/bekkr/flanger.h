/*
 * bk_flanger — feedback flanger.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A very short modulated delay (1 to 9 ms) mixed with the dry signal:
 * a true comb filter whose harmonically spaced notches sweep up and down
 * for the classic jet-engine whoosh. Positive feedback pushes it toward
 * a self-resonant metallic ring; negative feedback gives a rounder,
 * hollower tone. Unlike a phaser (inharmonic notches from all-passes),
 * this one has the pitched, zingy comb sound. Mono in, mono out.
 *
 * Topology: one delay line read by a Hermite-interpolated tap at 1 ms
 * plus a raised-cosine LFO times `depth`. Feedback is taken from the
 * swept tap, so the resonance tracks the comb.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_flanger_memory_size() for the size at your sample rate (4 KB at
 * 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_flanger_memory_size(48000.0f);
 *   bk_flanger f;
 *   bk_flanger_init(&f, 48000.0f, malloc(size), size);
 *   bk_flanger_set_param(&f, BK_FLANGER_FEEDBACK, 0.8f);
 *   bk_flanger_process(&f, buf, buf, n);
 */
#ifndef BEKKR_FLANGER_H
#define BEKKR_FLANGER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_flanger_param {
    BK_FLANGER_RATE = 0,  /* Hz, 0.05 .. 10, default 0.1443 */
    BK_FLANGER_DEPTH,     /* s, 0 .. 0.008, default 0.004: sweep range */
    BK_FLANGER_FEEDBACK,  /* -0.95 .. 0.95, default 0.4 */
    BK_FLANGER_MIX,       /* 0 .. 1 (dry .. wet), default 0.5 */
    BK_FLANGER_NUM_PARAMS
} bk_flanger_param;

typedef struct bk_flanger {
    float  params[BK_FLANGER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double phase_inc;
    double base_len, depth_len;  /* samples */
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double phase;
} bk_flanger;

size_t bk_flanger_memory_size(float sample_rate);
bk_status bk_flanger_init(bk_flanger *f, float sample_rate, void *memory, size_t memory_size);
void  bk_flanger_reset(bk_flanger *f);
void  bk_flanger_set_param(bk_flanger *f, int param, float value);
float bk_flanger_get_param(const bk_flanger *f, int param);
float bk_flanger_tick(bk_flanger *f, float in);
void  bk_flanger_process(bk_flanger *f, const float *in, float *out, int frames);

extern const bk_unit_class bk_flanger_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_FLANGER_H */
