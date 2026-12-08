/*
 * bk_air_exciter — top-octave exciter and high-frequency lift for a mix.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Adds top-octave sparkle that isn't in the source, the kind of polish
 * mastering adds. Heat synthesizes new harmonics above the crossover:
 * gentle settings read as sheen, high settings as an audible exciter.
 * Lift carries quiet high-frequency detail (reverb tails, cymbal decay,
 * texture) so it stays audible instead of sinking away. Crossover
 * places the split: lower reaches into presence, higher is pure air.
 * The dry signal always passes untouched, so it can brighten but never
 * dull. Sits well just before a final limiter. Stereo in, stereo out.
 *
 * Topology: per channel, a 2-pole state-variable highpass at the
 * crossover isolates the band. Heat: the band goes through a 2×
 * oversampled, slightly biased tanh (even harmonics, silvery rather than
 * brittle), then the same highpass again to strip intermodulation below
 * the crossover. Lift: stereo-linked upward compression of the band;
 * when its envelope (5 ms attack, 200 ms release) falls below ~−34 dBFS
 * it is raised by up to `lift` dB, smoothed over 50 ms. Both additions
 * are scaled by mix and summed onto the dry signal.
 *
 * References:
 *   R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 *   coefficients" (decimation lowpass).
 *   A. Simper, "Solving the continuous SVF equations using trapezoidal
 *   integration and equivalent currents", technical paper (crossover filters).
 *
 * Example:
 *   bk_air_exciter a;
 *   bk_air_exciter_init(&a, 48000.0f);
 *   bk_air_exciter_set_param(&a, BK_AIR_EXCITER_HEAT, 0.5f);
 *   bk_air_exciter_process(&a, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_AIR_EXCITER_H
#define BEKKR_AIR_EXCITER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_air_exciter_param {
    BK_AIR_EXCITER_CROSSOVER = 0,  /* Hz, 3000 .. 12000, default 6000 */
    BK_AIR_EXCITER_HEAT,           /* 0 .. 1, default 0.3: synthesized harmonics */
    BK_AIR_EXCITER_LIFT,           /* dB, 0 .. 6, default 1.2: max upward gain */
    BK_AIR_EXCITER_MIX,            /* 0 .. 1, default 1: amount of both additions */
    BK_AIR_EXCITER_NUM_PARAMS
} bk_air_exciter_param;

typedef struct bk_air_exciter {
    float  params[BK_AIR_EXCITER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double a1, a2, a3;            /* SVF highpass coefficients */
    double drive, bias, tb, inorm;
    double gmax;                  /* lift ceiling, linear */
    double atk, rel, kg;          /* envelope and gain smoothing */
    double lp[5];                 /* oversampler decimation lowpass */
    /* state */
    double split_ic1[2], split_ic2[2];
    double post_ic1[2], post_ic2[2];
    double os_hist[2][3];
    double os_lp[2][2];
    double env;
    double lift_gain;
} bk_air_exciter;

bk_status bk_air_exciter_init(bk_air_exciter *a, float sample_rate);
void  bk_air_exciter_reset(bk_air_exciter *a);
void  bk_air_exciter_set_param(bk_air_exciter *a, int param, float value);
float bk_air_exciter_get_param(const bk_air_exciter *a, int param);
/* One stereo frame, in place. */
void  bk_air_exciter_tick(bk_air_exciter *a, float *l, float *r);
void  bk_air_exciter_process(bk_air_exciter *a, const float *in_l, const float *in_r,
                             float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_air_exciter_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_AIR_EXCITER_H */
