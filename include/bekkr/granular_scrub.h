/*
 * bk_granular_scrub — scrubbable grain cloud over a two-second tape.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Continuously records the last two seconds of input; a cloud of grains
 * plays from around a chosen point in that recording. Position picks
 * the point (0 = the oldest audio, 1 = the newest), size sets each
 * grain's length, density how often grains fire (from sparse blips to a
 * thick overlapping cloud), and scatter spreads grain start points
 * around the position (0 = pinpoint, 1 = anywhere in the buffer).
 * Freeze stops recording so the material holds still while you scrub.
 * Always on, meant to be played by hand or under modulation: sweep
 * position slowly with an LFO for time-stretchy drift, or step scatter
 * with sample-and-hold for rhythmic chaos. Mono in, mono out.
 *
 * Topology: 2 s ring buffer; up to 16 Hann-windowed, Hermite-read grains
 * at unity pitch; the sum is scaled by 1/sqrt(overlap) once grains
 * overlap.
 *
 * Randomness: per-instance generator for scatter;
 * bk_granular_scrub_seed() makes a run reproducible and reset rewinds
 * to the last seed.
 *
 * Reset: like a tape machine's stop, reset keeps the recording while
 * freeze is on and clears it otherwise.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_granular_scrub_memory_size() (about 350 KB at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_granular_scrub_memory_size(48000.0f);
 *   bk_granular_scrub s;
 *   bk_granular_scrub_init(&s, 48000.0f, malloc(size), size);
 *   bk_granular_scrub_set_param(&s, BK_GRANULAR_SCRUB_POSITION, 0.5f);
 *   bk_granular_scrub_process(&s, buf, buf, n);
 */
#ifndef BEKKR_GRANULAR_SCRUB_H
#define BEKKR_GRANULAR_SCRUB_H

#include "bekkr/granular.h"  /* bk_granular_grain */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_granular_scrub_param {
    BK_GRANULAR_SCRUB_POSITION = 0,  /* 0 .. 1, default 0: oldest .. newest */
    BK_GRANULAR_SCRUB_SIZE,          /* s, 0.005 .. 0.2, default 0.02182: grain length */
    BK_GRANULAR_SCRUB_DENSITY,       /* Hz, 2 .. 200, default 20: grains per second */
    BK_GRANULAR_SCRUB_SCATTER,       /* 0 .. 1, default 0: start-point spread */
    BK_GRANULAR_SCRUB_FREEZE,        /* bool, default 0: stop recording */
    BK_GRANULAR_SCRUB_MIX,           /* 0 .. 1 (dry .. wet), default 1 */
    BK_GRANULAR_SCRUB_NUM_PARAMS
} bk_granular_scrub_param;

typedef struct bk_granular_scrub {
    float  params[BK_GRANULAR_SCRUB_NUM_PARAMS];
    double sample_rate;
    /* derived */
    int    grain_len;
    int    spawn_period;
    double scatter_max;   /* samples */
    double overlap;
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    int    clock;
    bk_granular_grain grains[BK_GRANULAR_NUM_GRAINS];
    uint32_t seed, rng;
} bk_granular_scrub;

size_t bk_granular_scrub_memory_size(float sample_rate);
bk_status bk_granular_scrub_init(bk_granular_scrub *s, float sample_rate, void *memory,
                                 size_t memory_size);
void  bk_granular_scrub_reset(bk_granular_scrub *s);
/* Seed the scatter randomness: the sequence restarts from `seed` now and
 * at every reset. 0 selects the default seed. */
void  bk_granular_scrub_seed(bk_granular_scrub *s, uint32_t seed);
void  bk_granular_scrub_set_param(bk_granular_scrub *s, int param, float value);
float bk_granular_scrub_get_param(const bk_granular_scrub *s, int param);
float bk_granular_scrub_tick(bk_granular_scrub *s, float in);
void  bk_granular_scrub_process(bk_granular_scrub *s, const float *in, float *out, int frames);

extern const bk_unit_class bk_granular_scrub_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_GRANULAR_SCRUB_H */
