/*
 * bk_tilt_eq — single-knob tilt EQ, stereo.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The classic mastering tilt: one move for overall tonal balance.
 * Positive tilt brightens (highs up, lows down), negative darkens; the
 * pivot is the frequency that stays put. A fast brightness/darkness
 * move that pairs naturally with a three-band EQ for finer shaping.
 * Stereo in, stereo out.
 *
 * Topology: per channel, a low shelf and a high shelf (RBJ cookbook,
 * Q 0.7) at the same pivot frequency with opposite gains of half the
 * tilt each, then a dry/wet mix.
 *
 * References:
 *   R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 *   coefficients".
 *
 * Example:
 *   bk_tilt_eq t;
 *   bk_tilt_eq_init(&t, 48000.0f);
 *   bk_tilt_eq_set_param(&t, BK_TILT_EQ_TILT, 3.0f);   // a touch brighter
 *   bk_tilt_eq_process(&t, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_TILT_EQ_H
#define BEKKR_TILT_EQ_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_tilt_eq_param {
    BK_TILT_EQ_TILT = 0,  /* dB, -12 .. 12, default 0: high-shelf minus low-shelf gain */
    BK_TILT_EQ_PIVOT,     /* Hz, 200 .. 4000, default 894.43 */
    BK_TILT_EQ_MIX,       /* 0 .. 1 (dry .. wet), default 1 */
    BK_TILT_EQ_NUM_PARAMS
} bk_tilt_eq_param;

typedef struct bk_tilt_eq {
    float  params[BK_TILT_EQ_NUM_PARAMS];
    double sample_rate;
    double coef[2][5];      /* low shelf, high shelf */
    double state[2][2][2];  /* [channel][shelf] */
} bk_tilt_eq;

bk_status bk_tilt_eq_init(bk_tilt_eq *t, float sample_rate);
void  bk_tilt_eq_reset(bk_tilt_eq *t);
void  bk_tilt_eq_set_param(bk_tilt_eq *t, int param, float value);
float bk_tilt_eq_get_param(const bk_tilt_eq *t, int param);
/* One stereo frame, in place. */
void  bk_tilt_eq_tick(bk_tilt_eq *t, float *l, float *r);
void  bk_tilt_eq_process(bk_tilt_eq *t, const float *in_l, const float *in_r,
                         float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_tilt_eq_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_TILT_EQ_H */
