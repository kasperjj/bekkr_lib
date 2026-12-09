/*
 * bk_saturate — gentle, level-compensated harmonic warmth.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Thickens without changing loudness: drive adds character, not volume.
 * Drive pushes the signal harder into the curve; warmth shifts the
 * harmonics from symmetric, fuzz-like odd orders toward rounder,
 * tube-style even orders. Good on pads and bass; reach for bk_distort
 * when you want damage instead of glow. Mono in, mono out.
 *
 * Topology: a memoryless tanh curve with a DC bias for asymmetry,
 * the bias offset subtracted back out and the result divided by the
 * curve's slope at rest, so quiet signals pass at exactly unity gain.
 *
 * Example:
 *   bk_saturate s;
 *   bk_saturate_init(&s, 48000.0f);
 *   bk_saturate_set_param(&s, BK_SATURATE_DRIVE, 12.0f);
 *   bk_saturate_set_param(&s, BK_SATURATE_WARMTH, 0.6f);
 *   bk_saturate_process(&s, buf, buf, n);    // in place
 */
#ifndef BEKKR_SATURATE_H
#define BEKKR_SATURATE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_saturate_param {
    BK_SATURATE_DRIVE = 0,  /* dB, 0 .. 20, default 8.94 */
    BK_SATURATE_WARMTH,     /* 0 .. 1, default 0.3: odd → even harmonics */
    BK_SATURATE_NUM_PARAMS
} bk_saturate_param;

typedef struct bk_saturate {
    float  params[BK_SATURATE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double drive;   /* linear input gain */
    double bias, tb, den;  /* den: small-signal slope, divided out */
} bk_saturate;

bk_status bk_saturate_init(bk_saturate *s, float sample_rate);
void  bk_saturate_reset(bk_saturate *s);
void  bk_saturate_set_param(bk_saturate *s, int param, float value);
float bk_saturate_get_param(const bk_saturate *s, int param);
float bk_saturate_tick(bk_saturate *s, float in);
void  bk_saturate_process(bk_saturate *s, const float *in, float *out, int frames);

extern const bk_unit_class bk_saturate_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SATURATE_H */
