/*
 * bk_transient_shaper — transient shaper with grit and crackle.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Reshapes the front and the body of each hit independently of level.
 * Attack softens or hardens the initial spike; sustain shortens or
 * lengthens the body. Grit adds saturation keyed to the transient, so
 * attacks get crunchier without dirtying the tail. Crackle scatters
 * sparse pops through the body (silence stays silent) for a dusty,
 * lo-fi texture. Especially effective on drums: soften a snappy hat,
 * harden a soft kick, glaze a snare with grit. Mono in, mono out.
 *
 * Topology: two peak followers on |input|, fast (2 ms attack) and slow
 * (80 ms attack), sharing a 150 ms release. Their difference is the
 * transient portion, the slow follower the body; the input is scaled by
 * a blend of an attack gain and a sustain gain in proportion to those
 * portions. Then transient-keyed tanh saturation, then randomly timed
 * impulses scaled by the body envelope, then a ±4 safety clamp.
 *
 * Randomness: crackle timing comes from a per-instance generator, so
 * renders are repeatable; bk_transient_shaper_seed() picks the sequence
 * and reset restarts it.
 *
 * Example:
 *   bk_transient_shaper t;
 *   bk_transient_shaper_init(&t, 48000.0f);
 *   bk_transient_shaper_set_param(&t, BK_TRANSIENT_SHAPER_ATTACK, 0.6f);
 *   bk_transient_shaper_set_param(&t, BK_TRANSIENT_SHAPER_SUSTAIN, -0.4f);
 *   bk_transient_shaper_process(&t, buf, buf, n);
 */
#ifndef BEKKR_TRANSIENT_SHAPER_H
#define BEKKR_TRANSIENT_SHAPER_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_transient_shaper_param {
    BK_TRANSIENT_SHAPER_ATTACK = 0,  /* -1 .. 1, default 0: soften .. harden the spike */
    BK_TRANSIENT_SHAPER_SUSTAIN,     /* -1 .. 1, default 0: shorten .. lengthen the body */
    BK_TRANSIENT_SHAPER_GRIT,        /* 0 .. 1, default 0: transient saturation */
    BK_TRANSIENT_SHAPER_CRACKLE,     /* 0 .. 1, default 0: pops in the body */
    BK_TRANSIENT_SHAPER_NUM_PARAMS
} bk_transient_shaper_param;

typedef struct bk_transient_shaper {
    float  params[BK_TRANSIENT_SHAPER_NUM_PARAMS];
    double sample_rate;
    uint32_t seed;
    /* derived */
    double fast_atk, slow_atk, rel;
    /* runtime state */
    double env_fast, env_slow;
    int    crackle_wait;   /* samples until the next pop may fire */
    uint32_t rng;
} bk_transient_shaper;

bk_status bk_transient_shaper_init(bk_transient_shaper *t, float sample_rate);
void  bk_transient_shaper_reset(bk_transient_shaper *t);
/* Seed the crackle generator: the sequence restarts from `seed` now and
 * at every reset. 0 selects the default seed. */
void  bk_transient_shaper_seed(bk_transient_shaper *t, uint32_t seed);
void  bk_transient_shaper_set_param(bk_transient_shaper *t, int param, float value);
float bk_transient_shaper_get_param(const bk_transient_shaper *t, int param);
float bk_transient_shaper_tick(bk_transient_shaper *t, float in);
void  bk_transient_shaper_process(bk_transient_shaper *t, const float *in, float *out,
                                  int frames);

extern const bk_unit_class bk_transient_shaper_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_TRANSIENT_SHAPER_H */
