/*
 * bk_parametric_eq — three-band EQ with a sweepable mid (mono and stereo).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A broad, musical three-band EQ: low shelf at 100 Hz, a sweepable mid
 * bell (200 Hz .. 4 kHz, Q 0.7) and a high shelf at 8 kHz, each ±12 dB
 * and flat at 0 dB. Put the mid where the useful move lives: cut mud
 * around 300 Hz, lift presence around 2 kHz, carve a pocket in between.
 * Two units share the same sound:
 *   bk_parametric_eq          mono in, mono out (per-track)
 *   bk_parametric_eq_stereo   stereo in, stereo out (mix bus), one
 *                             filter set per channel, shared settings
 *
 * Topology: three RBJ-cookbook biquads in series (low shelf → peak →
 * high shelf), transposed direct form II.
 *
 * References:
 *   R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 *   coefficients".
 *
 * Example:
 *   bk_parametric_eq eq;
 *   bk_parametric_eq_init(&eq, 48000.0f);
 *   bk_parametric_eq_set_param(&eq, BK_PARAMETRIC_EQ_MID_FREQUENCY, 300.0f);
 *   bk_parametric_eq_set_param(&eq, BK_PARAMETRIC_EQ_MID, -4.0f);
 *   bk_parametric_eq_process(&eq, buf, buf, n);
 */
#ifndef BEKKR_PARAMETRIC_EQ_H
#define BEKKR_PARAMETRIC_EQ_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared by the mono and stereo units. */
typedef enum bk_parametric_eq_param {
    BK_PARAMETRIC_EQ_LOW = 0,        /* dB, -12 .. 12, default 0: shelf at 100 Hz */
    BK_PARAMETRIC_EQ_MID,            /* dB, -12 .. 12, default 0: bell */
    BK_PARAMETRIC_EQ_HIGH,           /* dB, -12 .. 12, default 0: shelf at 8 kHz */
    BK_PARAMETRIC_EQ_MID_FREQUENCY,  /* Hz, 200 .. 4000, default 894.43 */
    BK_PARAMETRIC_EQ_NUM_PARAMS
} bk_parametric_eq_param;

typedef struct bk_parametric_eq {
    float  params[BK_PARAMETRIC_EQ_NUM_PARAMS];
    double sample_rate;
    double coef[3][5];   /* low, mid, high biquads */
    double state[3][2];
} bk_parametric_eq;

typedef struct bk_parametric_eq_stereo {
    float  params[BK_PARAMETRIC_EQ_NUM_PARAMS];
    double sample_rate;
    double coef[3][5];
    double state[2][3][2];  /* [channel][band] */
} bk_parametric_eq_stereo;

bk_status bk_parametric_eq_init(bk_parametric_eq *e, float sample_rate);
void  bk_parametric_eq_reset(bk_parametric_eq *e);
void  bk_parametric_eq_set_param(bk_parametric_eq *e, int param, float value);
float bk_parametric_eq_get_param(const bk_parametric_eq *e, int param);
float bk_parametric_eq_tick(bk_parametric_eq *e, float in);
void  bk_parametric_eq_process(bk_parametric_eq *e, const float *in, float *out, int frames);

bk_status bk_parametric_eq_stereo_init(bk_parametric_eq_stereo *e, float sample_rate);
void  bk_parametric_eq_stereo_reset(bk_parametric_eq_stereo *e);
void  bk_parametric_eq_stereo_set_param(bk_parametric_eq_stereo *e, int param, float value);
float bk_parametric_eq_stereo_get_param(const bk_parametric_eq_stereo *e, int param);
/* One stereo frame, in place. */
void  bk_parametric_eq_stereo_tick(bk_parametric_eq_stereo *e, float *l, float *r);
void  bk_parametric_eq_stereo_process(bk_parametric_eq_stereo *e,
                                      const float *in_l, const float *in_r,
                                      float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_parametric_eq_class;
extern const bk_unit_class bk_parametric_eq_stereo_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PARAMETRIC_EQ_H */
