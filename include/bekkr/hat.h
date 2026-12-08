/*
 * bk_hat — classic analog drum machine hi-hat / cymbal.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Six square oscillators at inharmonic ratios give the metallic, ringy
 * character; blend in white noise for a softer cymbal or ride feel. A
 * highpass strips the body and a resonant bandpass sets the shimmer.
 * Short decays are closed hats, longer ones open hats and splashes.
 * Generator: no input, mono output, peaks at about ±velocity.
 *
 * Topology: six naive square oscillators (205.3, 304.4, 369.6, 522.7,
 * 540 and 800 Hz, all transposed by `tune`) averaged → equal-power
 * crossfade with white noise → state-variable highpass (Q 0.7) →
 * resonant state-variable bandpass, level-compensated by 1/sqrt(Q) →
 * tanh soft clip → exponential amp envelope. Triggers do not reset the
 * oscillator phases, so successive hits differ slightly. Once the amp
 * envelope falls below -80 dB the voice idles (oscillators, filters and
 * noise pause).
 *
 * The noise comes from a per-instance generator, so renders are
 * repeatable: bk_hat_reset() restarts it from the seed. Give layered
 * instances different seeds with bk_hat_seed().
 *
 * Triggering: bk_hat_trigger(). Through the generic class, note_on
 * fires the voice and ignores the note frequency; there is no note_off.
 * For a choked open/closed pair, use one instance and change `decay`
 * before each trigger: a new trigger restarts the envelope.
 *
 * References:
 *   A. Simper, "Solving the continuous SVF equations using trapezoidal
 *   integration and equivalent currents", technical paper.
 *
 * Example:
 *   bk_hat h;
 *   bk_hat_init(&h, 48000.0f);
 *   bk_hat_set_param(&h, BK_HAT_DECAY, 0.4f);   // open hat
 *   bk_hat_trigger(&h, 0.7f);
 *   bk_hat_process(&h, out, n);
 */
#ifndef BEKKR_HAT_H
#define BEKKR_HAT_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_hat_param {
    BK_HAT_TUNE = 0,    /* st, -12 .. 24, default 6 */
    BK_HAT_DECAY,       /* s, 0.01 .. 1.5, default 0.0696 */
    BK_HAT_NOISE,       /* 0 .. 1, default 0 */
    BK_HAT_HIGHPASS,    /* Hz, 200 .. 8000, default 1829 */
    BK_HAT_TONE,        /* Hz, 1000 .. 14000, default 5559 */
    BK_HAT_RESONANCE,   /* 0 .. 1, default 0.3 (Q 0.7 .. 12) */
    BK_HAT_NUM_PARAMS
} bk_hat_param;

typedef struct bk_hat {
    float  params[BK_HAT_NUM_PARAMS];
    double sample_rate;
    uint32_t seed;
    /* derived */
    double dt[6];              /* oscillator phase increments */
    double g_hp, g_bp, k_bp, sqrt_q;
    double amp_coef;
    double noise_gain;         /* sample-rate compensation for the noise */
    double max_hz;             /* filter frequency ceiling */
    /* state */
    double phases[6];
    double amp;
    double hp[2], bp[2];       /* filter states */
    uint32_t rng;
} bk_hat;

bk_status bk_hat_init(bk_hat *h, float sample_rate);
/* Silence the voice, zero phases and filters, restart the noise. */
void  bk_hat_reset(bk_hat *h);
void  bk_hat_set_param(bk_hat *h, int param, float value);
float bk_hat_get_param(const bk_hat *h, int param);
/* Seed the noise generator: the sequence restarts from `seed` now and
 * at every reset. 0 selects this voice's own default seed (each drum
 * has a different one, so layered voices don't share noise). */
void  bk_hat_seed(bk_hat *h, uint32_t seed);
/* Fire the voice. `velocity` 0 .. 1 sets the peak level. */
void  bk_hat_trigger(bk_hat *h, float velocity);
float bk_hat_tick(bk_hat *h);
void  bk_hat_process(bk_hat *h, float *out, int frames);
/* Nonzero while the hit is still sounding (amp envelope above -80 dB). */
int   bk_hat_active(const bk_hat *h);

extern const bk_unit_class bk_hat_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_HAT_H */
