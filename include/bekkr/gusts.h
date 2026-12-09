/*
 * bk_gusts — wind-gust modulator: calm, then a turbulent swell, then calm.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A quiet baseline (0) that every so often swells into a gust: a
 * rounded rise, a short plateau and a fall back to calm, with
 * turbulence riding on top while the gust blows. Adds weather-like
 * life to a parameter that should mostly sit still: filter openings on
 * a pad, wind noise level, reverb send, a detune that occasionally
 * flutters.
 *
 * `rate` is the average number of gusts per minute. `regularity` sets
 * how evenly they are spaced: 1 is a steady pulse, 0 is as random as
 * real wind (exponentially distributed gaps). `intensity` is the
 * gusts' strength; `wildness` makes them longer (about 1 s at 0, 6 s
 * at 1), more varied in strength and more turbulent (noise from a slow
 * sway to a fast flutter). note_on starts a gust immediately, its
 * strength scaled by velocity.
 *
 * Randomness: bk_gusts_seed() makes the weather repeatable; it
 * restarts from the seed on every reset.
 *
 * Outputs (both unipolar 0 .. 1): out, the gust with turbulence; and
 * envelope, the smooth swell alone.
 *
 * Example — gusts opening a filter:
 *   bk_gusts g;
 *   bk_gusts_init(&g, 48000.0f);
 *   const bk_param_info *cut = &bk_svf_class.params[BK_SVF_CUTOFF];
 *   float m = bk_gusts_tick(&g, NULL);
 *   bk_svf_set_param(&f, BK_SVF_CUTOFF, bk_param_modulate(cut, 400.0f, 0.5f * m));
 */
#ifndef BEKKR_GUSTS_H
#define BEKKR_GUSTS_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_gusts_param {
    BK_GUSTS_RATE = 0,     /* gusts per minute, 0.5 .. 60, default 4 */
    BK_GUSTS_INTENSITY,    /* 0 .. 1, default 0.7 */
    BK_GUSTS_WILDNESS,     /* 0 .. 1, default 0.4 */
    BK_GUSTS_REGULARITY,   /* 0 .. 1, default 0.3 */
    BK_GUSTS_NUM_PARAMS
} bk_gusts_param;

typedef struct bk_gusts {
    float    params[BK_GUSTS_NUM_PARAMS];
    double   sample_rate;
    /* derived */
    double   noise_inc;     /* turbulence: new targets per sample */
    /* state */
    double   until_next;    /* samples until the next scheduled gust */
    double   pos, len;      /* progress into the current gust 0 .. 1, length (s) */
    double   peak;
    double   env;           /* last envelope value × peak */
    double   n_prev, n_next, n_phase;
    uint32_t seed, rng;
} bk_gusts;

bk_status bk_gusts_init(bk_gusts *g, float sample_rate);
void  bk_gusts_reset(bk_gusts *g);
void  bk_gusts_set_param(bk_gusts *g, int param, float value);
float bk_gusts_get_param(const bk_gusts *g, int param);
void  bk_gusts_seed(bk_gusts *g, uint32_t seed);
/* Start a gust now with strength intensity × `strength` (0 .. 1). */
void  bk_gusts_trigger(bk_gusts *g, float strength);
/* One sample. Returns `out`; writes the envelope output if non-NULL. */
float bk_gusts_tick(bk_gusts *g, float *envelope);
/* Block. `envelope` may be NULL. */
void  bk_gusts_process(bk_gusts *g, float *out, float *envelope, int frames);

extern const bk_unit_class bk_gusts_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_GUSTS_H */
