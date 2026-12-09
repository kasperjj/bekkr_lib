/*
 * bk_snare — snare / tom / percussion synth voice.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Far more flexible than a fixed snare: a tuned oscillator crossfades
 * with white noise into a resonant lowpass, with separate envelopes for
 * amp, filter and pitch. Balanced noise and tone make a snappy snare;
 * little noise with a pitch sweep makes a tom; high resonance and little
 * noise give metallic clangs and zaps. Generator: no input, mono output,
 * peaks at about ±velocity.
 *
 * Topology: sine oscillator (tune + pitch envelope, fixed 30 ms time
 * constant) with tanh shaping → equal-power crossfade with white noise →
 * trapezoidal state-variable lowpass (cutoff + filter envelope, fixed
 * 150 ms time constant) → tanh soft clip → exponential amp envelope.
 * Each trigger restarts the oscillator phase; the filter state carries
 * over between hits. Once the amp envelope falls below -80 dB the voice
 * idles (oscillator, filter and noise pause).
 *
 * The noise comes from a per-instance generator, so renders are
 * repeatable: bk_snare_reset() restarts it from the seed. Give layered
 * instances different seeds with bk_snare_seed().
 *
 * Triggering: bk_snare_trigger(). Through the generic class, note_on
 * fires the voice and ignores the note frequency; there is no note_off.
 *
 * References:
 *   A. Simper, "Solving the continuous SVF equations using trapezoidal
 *   integration and equivalent currents", technical paper.
 *
 * Example:
 *   bk_snare s;
 *   bk_snare_init(&s, 48000.0f);
 *   bk_snare_set_param(&s, BK_SNARE_NOISE, 0.2f);       // tom
 *   bk_snare_set_param(&s, BK_SNARE_PITCH_SWEEP, 12.0f);
 *   bk_snare_trigger(&s, 0.8f);
 *   bk_snare_process(&s, out, n);
 */
#ifndef BEKKR_SNARE_H
#define BEKKR_SNARE_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_snare_param {
    BK_SNARE_TUNE = 0,      /* Hz, 60 .. 600, default 150.7 */
    BK_SNARE_SHAPE,         /* 0 .. 1, default 0.25 */
    BK_SNARE_NOISE,         /* 0 .. 1, default 0.65 */
    BK_SNARE_CUTOFF,        /* Hz, 200 .. 12000, default 3513 */
    BK_SNARE_RESONANCE,     /* 0 .. 1, default 0.2 (Q 0.5 .. 6) */
    BK_SNARE_FILTER_SWEEP,  /* st, 0 .. 36, default 21.6 */
    BK_SNARE_PITCH_SWEEP,   /* st, 0 .. 24, default 6 */
    BK_SNARE_DECAY,         /* s, 0.008 .. 1.5, default 0.1908 */
    BK_SNARE_NUM_PARAMS
} bk_snare_param;

typedef struct bk_snare {
    float  params[BK_SNARE_NUM_PARAMS];
    double sample_rate;
    uint32_t seed;
    /* derived */
    double amp_coef, filt_coef, pitch_coef;
    double noise_gain;   /* sample-rate compensation for the noise */
    double max_hz;       /* filter cutoff ceiling */
    /* state */
    double phase;
    double amp, filt_env, pitch_env;
    double svf[2];       /* filter state */
    uint32_t rng;
} bk_snare;

bk_status bk_snare_init(bk_snare *s, float sample_rate);
/* Silence the voice, clear the filter and restart the noise sequence. */
void  bk_snare_reset(bk_snare *s);
void  bk_snare_set_param(bk_snare *s, int param, float value);
float bk_snare_get_param(const bk_snare *s, int param);
/* Seed the noise generator: the sequence restarts from `seed` now and
 * at every reset. 0 selects this voice's own default seed (each drum
 * has a different one, so layered voices don't share noise). */
void  bk_snare_seed(bk_snare *s, uint32_t seed);
/* Fire the voice. `velocity` 0 .. 1 sets the peak level. */
void  bk_snare_trigger(bk_snare *s, float velocity);
float bk_snare_tick(bk_snare *s);
void  bk_snare_process(bk_snare *s, float *out, int frames);
/* Nonzero while the hit is still sounding (amp envelope above -80 dB). */
int   bk_snare_active(const bk_snare *s);

extern const bk_unit_class bk_snare_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SNARE_H */
