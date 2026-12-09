/*
 * bk_bitcrusher — lo-fi bit-depth and sample-rate reduction.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Vintage digital, early-sampler texture rather than analog warmth.
 * Bits reduces resolution from 16 (clean) down to 1 (a square wave
 * through the quantization steps). Rate holds each captured sample to
 * emulate a lower sample rate, folding staircase aliasing into the
 * audio. Drive adds gain before quantization so quiet material gets
 * pushed into the harsher steps. Mono in, mono out.
 *
 * Topology: gain → sample-and-hold clocked at `rate` Hz → quantizer
 * (round to 2^(bits−1) steps per unit, clamped to ±1) → dry/wet mix.
 * The hold clock keeps fractional periods, so any target rate is exact
 * on average at any host rate.
 *
 * Example:
 *   bk_bitcrusher c;
 *   bk_bitcrusher_init(&c, 48000.0f);
 *   bk_bitcrusher_set_param(&c, BK_BITCRUSHER_BITS, 6.0f);
 *   bk_bitcrusher_set_param(&c, BK_BITCRUSHER_RATE, 8000.0f);
 *   bk_bitcrusher_process(&c, buf, buf, n);
 */
#ifndef BEKKR_BITCRUSHER_H
#define BEKKR_BITCRUSHER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_bitcrusher_param {
    BK_BITCRUSHER_BITS = 0,  /* int, 1 .. 16, default 11 */
    BK_BITCRUSHER_RATE,      /* Hz, 500 .. 48000, default 4009 (44100 / 11) */
    BK_BITCRUSHER_DRIVE,     /* dB, 0 .. 15.6 (1× .. 6×), default 6.02 */
    BK_BITCRUSHER_MIX,       /* 0 .. 1 (dry .. wet), default 1 */
    BK_BITCRUSHER_NUM_PARAMS
} bk_bitcrusher_param;

typedef struct bk_bitcrusher {
    float  params[BK_BITCRUSHER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double drive;        /* linear gain */
    double half_levels;  /* 2^(bits-1) */
    double hold_period;  /* samples per captured value, >= 1 */
    /* state */
    double hold_pos;
    float  held;
} bk_bitcrusher;

bk_status bk_bitcrusher_init(bk_bitcrusher *c, float sample_rate);
void  bk_bitcrusher_reset(bk_bitcrusher *c);
void  bk_bitcrusher_set_param(bk_bitcrusher *c, int param, float value);
float bk_bitcrusher_get_param(const bk_bitcrusher *c, int param);
float bk_bitcrusher_tick(bk_bitcrusher *c, float in);
void  bk_bitcrusher_process(bk_bitcrusher *c, const float *in, float *out, int frames);

extern const bk_unit_class bk_bitcrusher_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_BITCRUSHER_H */
