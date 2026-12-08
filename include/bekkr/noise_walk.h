/*
 * bk_noise_walk — a walk through a 2D gradient-noise landscape.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The output is the height of a smooth, hilly noise terrain at a point
 * that travels across it in a straight line at `speed` (grid cells per
 * second) and `angle`. The result is bounded, never-repeating,
 * organically varying modulation: slower and more coherent than random
 * steps, less regular than an LFO. `detail` layers finer octaves of the
 * terrain for a rougher path.
 *
 * `x` / `y` offset the point within an 8 × 8-cell neighbourhood. With
 * speed 0 the unit is a pure field lookup, as in the original design:
 * drive x / y from other sources (a slow LFO for long journeys, a
 * random LFO for jumps to repeatable places) and the output follows the
 * terrain under them. Both mechanisms combine.
 *
 * Seeding picks the starting place in the field, so instances with
 * different seeds walk different paths.
 *
 * Outputs (both bipolar -1 .. 1): out, and second — the terrain read at
 * a distant, unrelated spot along a parallel path: similar character,
 * independent motion (e.g. pan and filter).
 *
 * References:
 *   K. Perlin, "Improving noise", ACM Transactions on Graphics 21(3)
 *   (Proc. SIGGRAPH 2002), 2002 — permutation table and quintic fade,
 *   here in a 2D slice with eight gradient directions.
 *
 * Example — slow drift on a delay's mix:
 *   bk_noise_walk w;
 *   bk_noise_walk_init(&w, 48000.0f);
 *   bk_noise_walk_set_param(&w, BK_NOISE_WALK_SPEED, 0.1f);
 *   const bk_param_info *mix = &bk_delay_class.params[BK_DELAY_MIX];
 *   float m = bk_noise_walk_tick(&w, NULL);
 *   bk_delay_set_param(&d, BK_DELAY_MIX, bk_param_modulate(mix, 0.3f, 0.2f * m));
 */
#ifndef BEKKR_NOISE_WALK_H
#define BEKKR_NOISE_WALK_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_noise_walk_param {
    BK_NOISE_WALK_SPEED = 0,  /* cells/s, 0 .. 20, default 0.3 */
    BK_NOISE_WALK_ANGLE,      /* degrees, 0 .. 360, default 30 */
    BK_NOISE_WALK_X,          /* 0 .. 1, default 0.5 (× 8 cells) */
    BK_NOISE_WALK_Y,          /* 0 .. 1, default 0.5 (× 8 cells) */
    BK_NOISE_WALK_DETAIL,     /* int, 1 .. 4 octaves, default 1 */
    BK_NOISE_WALK_NUM_PARAMS
} bk_noise_walk_param;

typedef struct bk_noise_walk {
    float    params[BK_NOISE_WALK_NUM_PARAMS];
    double   sample_rate;
    /* derived */
    double   dx, dy;        /* cells per sample */
    /* state */
    double   px, py;        /* travelled position, wrapped to the field period */
    double   ox, oy;        /* seed-chosen start place */
    uint32_t seed;
} bk_noise_walk;

bk_status bk_noise_walk_init(bk_noise_walk *w, float sample_rate);
void  bk_noise_walk_reset(bk_noise_walk *w);
void  bk_noise_walk_set_param(bk_noise_walk *w, int param, float value);
float bk_noise_walk_get_param(const bk_noise_walk *w, int param);
void  bk_noise_walk_seed(bk_noise_walk *w, uint32_t seed);
/* One sample. Returns `out`; writes the second output if non-NULL. */
float bk_noise_walk_tick(bk_noise_walk *w, float *second);
/* Block. `second` may be NULL. */
void  bk_noise_walk_process(bk_noise_walk *w, float *out, float *second, int frames);

extern const bk_unit_class bk_noise_walk_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_NOISE_WALK_H */
