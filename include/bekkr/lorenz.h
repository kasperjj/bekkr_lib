/*
 * bk_lorenz — Lorenz attractor: smooth deterministic chaos, three outputs.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The third kind of movement, between an LFO's repetition and random
 * steps: the Lorenz system orbits one lobe, then the other, swinging
 * around a few times before hopping unpredictably — smooth, organic,
 * never repeating. Its three coordinates move together but differently:
 * route x, y and z to three params and one gesture ripples through the
 * patch in related ways that three separate LFOs never manage.
 *
 *   dx/dt = σ (y − x),  dy/dt = x (ρ − z) − y,  dz/dt = x y − β z
 *
 * with σ = 10 and β = 8/3 as in Lorenz's paper. `chaos` sets ρ from 25
 * (calm, long stays on each lobe) to 40 (restless lobe-hopping); ρ
 * stays above 24.74 so the motion never settles into a fixed point.
 * `rate` sets the speed as roughly the number of swings per second.
 * Integration is 4th-order Runge-Kutta every sample.
 *
 * Outputs (all bipolar -1 .. 1, scaled to the attractor's extent at the
 * current ρ): x swings between the lobes (sign = which lobe), y is a
 * faster, more nervous relative of x, z pulses once per swing.
 *
 * Reset starts on the attractor (after a short silent run-in) at a
 * place chosen by the seed: bk_lorenz_seed() gives each instance its
 * own, repeatable trajectory.
 *
 * Reference:
 *   E. N. Lorenz, "Deterministic nonperiodic flow", Journal of the
 *   Atmospheric Sciences 20(2), 1963.
 *
 * Example — x pans, z opens a filter:
 *   bk_lorenz z;
 *   bk_lorenz_init(&z, 48000.0f);
 *   float o[BK_LORENZ_NUM_OUTPUTS];
 *   bk_lorenz_tick(&z, o);
 *   const bk_param_info *cut = &bk_svf_class.params[BK_SVF_CUTOFF];
 *   bk_svf_set_param(&f, BK_SVF_CUTOFF, bk_param_modulate(cut, 900.0f, 0.3f * o[2]));
 */
#ifndef BEKKR_LORENZ_H
#define BEKKR_LORENZ_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_LORENZ_NUM_OUTPUTS 3   /* x, y, z */

typedef enum bk_lorenz_param {
    BK_LORENZ_RATE = 0,   /* Hz (approx. swings per second), 0.01 .. 20, default 0.3 */
    BK_LORENZ_CHAOS,      /* 0 .. 1, default 0.5 (ρ = 25 .. 40) */
    BK_LORENZ_NUM_PARAMS
} bk_lorenz_param;

typedef struct bk_lorenz {
    float    params[BK_LORENZ_NUM_PARAMS];
    double   sample_rate;
    /* derived */
    double   h;              /* integration step (model time per sample) */
    double   rho;
    double   sx, sy, zc, sz; /* output scaling */
    /* state */
    double   x, y, z;
    uint32_t seed;
} bk_lorenz;

bk_status bk_lorenz_init(bk_lorenz *l, float sample_rate);
void  bk_lorenz_reset(bk_lorenz *l);
void  bk_lorenz_set_param(bk_lorenz *l, int param, float value);
float bk_lorenz_get_param(const bk_lorenz *l, int param);
void  bk_lorenz_seed(bk_lorenz *l, uint32_t seed);
/* One sample: writes x, y, z to out[0..2]. */
void  bk_lorenz_tick(bk_lorenz *l, float out[BK_LORENZ_NUM_OUTPUTS]);
/* Block. Any output pointer may be NULL. */
void  bk_lorenz_process(bk_lorenz *l, float *x, float *y, float *z, int frames);

extern const bk_unit_class bk_lorenz_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_LORENZ_H */
