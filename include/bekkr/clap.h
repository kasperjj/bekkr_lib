/*
 * bk_clap — classic analog drum machine hand clap.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Four short noise bursts in quick succession (the feel of several
 * people clapping at once) followed by a longer noise tail (the room),
 * all through a resonant bandpass. Spread loosens the timing from a
 * tight machine clap to a sloppy, scattered ensemble. Generator: no
 * input, mono output, peaks at about ±1 (the bandpass output is soft
 * clipped, velocity scales what goes into it).
 *
 * Topology: at each trigger, burst onsets are scheduled 9, 10 and 12 ms
 * apart (each jittered by up to ±spread/2 of its interval, minimum 1 ms).
 * Each burst restarts a fast 8 ms envelope; the fourth also starts the
 * tail envelope (time constant `decay`, level `tail`). White noise × the
 * summed envelopes → state-variable bandpass (Q 2.5) level-compensated
 * by 1/sqrt(Q) → tanh soft clip. Once both envelopes fall below -80 dB
 * and no bursts are pending, the voice idles.
 *
 * The noise and the timing jitter come from a per-instance generator,
 * so renders are repeatable: bk_clap_reset() restarts it from the seed.
 * Give layered instances different seeds with bk_clap_seed().
 *
 * Triggering: bk_clap_trigger(). Through the generic class, note_on
 * fires the voice and ignores the note frequency; there is no note_off.
 * `spread` is read at trigger time.
 *
 * References:
 *   A. Simper, "Solving the continuous SVF equations using trapezoidal
 *   integration and equivalent currents", technical paper.
 *
 * Example:
 *   bk_clap c;
 *   bk_clap_init(&c, 48000.0f);
 *   bk_clap_set_param(&c, BK_CLAP_SPREAD, 0.6f);
 *   bk_clap_trigger(&c, 1.0f);
 *   bk_clap_process(&c, out, n);
 */
#ifndef BEKKR_CLAP_H
#define BEKKR_CLAP_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_clap_param {
    BK_CLAP_TONE = 0,   /* Hz, 300 .. 3000, default 948.7 */
    BK_CLAP_DECAY,      /* s, 0.05 .. 1.5, default 0.2276 */
    BK_CLAP_TAIL,       /* 0 .. 1, default 0.6 */
    BK_CLAP_SPREAD,     /* 0 .. 1, default 0.25 */
    BK_CLAP_NUM_PARAMS
} bk_clap_param;

typedef struct bk_clap {
    float  params[BK_CLAP_NUM_PARAMS];
    double sample_rate;
    uint32_t seed;
    /* derived */
    double g, burst_coef, tail_coef;
    double noise_gain;     /* sample-rate compensation for the noise */
    /* state */
    int    burst_times[4]; /* onsets in samples after the trigger */
    int    burst_idx;      /* next burst to fire; 4 = none pending */
    int    samples_since;
    double velocity;
    double burst_env, tail_env;
    double svf[2];         /* filter state */
    uint32_t rng;
} bk_clap;

bk_status bk_clap_init(bk_clap *c, float sample_rate);
/* Silence the voice, cancel pending bursts, restart the noise. */
void  bk_clap_reset(bk_clap *c);
void  bk_clap_set_param(bk_clap *c, int param, float value);
float bk_clap_get_param(const bk_clap *c, int param);
/* Seed the noise generator: the sequence restarts from `seed` now and
 * at every reset. 0 selects this voice's own default seed (each drum
 * has a different one, so layered voices don't share noise). */
void  bk_clap_seed(bk_clap *c, uint32_t seed);
/* Fire the voice. `velocity` 0 .. 1 sets the burst and tail level. */
void  bk_clap_trigger(bk_clap *c, float velocity);
float bk_clap_tick(bk_clap *c);
void  bk_clap_process(bk_clap *c, float *out, int frames);
/* Nonzero while bursts are pending or either envelope is above -80 dB. */
int   bk_clap_active(const bk_clap *c);

extern const bk_unit_class bk_clap_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_CLAP_H */
