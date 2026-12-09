/*
 * bk_granular — granular delay.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A tape-head granular delay: the input is recorded into a two-second
 * buffer and a stream of short windowed grains is played back from a
 * point `time` seconds behind the write head. Texture morphs from
 * sparse, long grains (a stuttering, broken-up echo) to dense, short
 * ones (a shimmering cloud). Pitch transposes the grains, jitter
 * scatters each grain's position and pitch for a looser, more organic
 * cloud, and feedback writes the cloud back into the buffer through a
 * soft saturator so textures evolve and smear over time. Great on pads,
 * plucks and vocals; set pitch to +12 with feedback for shimmer.
 * Mono in, mono out.
 *
 * Topology: 2 s ring buffer, write = tanh(input + wet · feedback).
 * Up to 16 Hann-windowed grains, Hermite-interpolated reads, spawned at
 * a fixed rate; the grain sum is scaled down by the overlap so density
 * changes don't jump in level.
 *
 * Randomness: grain jitter and per-grain level come from a per-instance
 * generator. bk_granular_seed() makes a run reproducible; reset rewinds
 * it to the last seed.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_granular_memory_size() (about 350 KB at 44.1 kHz).
 *
 * Tempo sync is up to the host: bk_beats_to_seconds(0.5f, bpm) gives an
 * eighth note for `time`.
 *
 * Example:
 *   size_t size = bk_granular_memory_size(48000.0f);
 *   bk_granular g;
 *   bk_granular_init(&g, 48000.0f, malloc(size), size);
 *   bk_granular_set_param(&g, BK_GRANULAR_PITCH, 12.0f);
 *   bk_granular_process(&g, buf, buf, n);
 */
#ifndef BEKKR_GRANULAR_H
#define BEKKR_GRANULAR_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_granular_param {
    BK_GRANULAR_TIME = 0,  /* s, 0.01 .. 2, default 0.25: tap behind the write head */
    BK_GRANULAR_TEXTURE,   /* 0 .. 1, default 0.5: sparse+long .. dense+short */
    BK_GRANULAR_PITCH,     /* st, -24 .. 24, default 0 */
    BK_GRANULAR_JITTER,    /* 0 .. 1, default 0.3: random position + pitch */
    BK_GRANULAR_FEEDBACK,  /* 0 .. 1, default 0.3 */
    BK_GRANULAR_MIX,       /* 0 .. 1 (dry .. wet), default 0.5 */
    BK_GRANULAR_NUM_PARAMS
} bk_granular_param;

#define BK_GRANULAR_NUM_GRAINS 16

/* One grain. Private; shared by the granular units. */
typedef struct bk_granular_grain {
    double pos;     /* fractional read position in the buffer */
    double phase;   /* 0..1 through the window */
    double pitch;   /* read increment per sample */
    double amp;
    int    length;  /* samples */
    int    active;
} bk_granular_grain;

typedef struct bk_granular {
    float  params[BK_GRANULAR_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double base_ratio;
    int    delay_samples;
    int    grain_len;
    int    spawn_interval;
    double overlap;
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    int    clock;          /* samples until the next grain */
    bk_granular_grain grains[BK_GRANULAR_NUM_GRAINS];
    uint32_t seed, rng;
} bk_granular;

size_t bk_granular_memory_size(float sample_rate);
bk_status bk_granular_init(bk_granular *g, float sample_rate, void *memory, size_t memory_size);
void  bk_granular_reset(bk_granular *g);
/* Seed the grain randomness: the sequence restarts from `seed` now and
 * at every reset. 0 selects the default seed. */
void  bk_granular_seed(bk_granular *g, uint32_t seed);
void  bk_granular_set_param(bk_granular *g, int param, float value);
float bk_granular_get_param(const bk_granular *g, int param);
float bk_granular_tick(bk_granular *g, float in);
void  bk_granular_process(bk_granular *g, const float *in, float *out, int frames);

extern const bk_unit_class bk_granular_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_GRANULAR_H */
