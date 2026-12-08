/*
 * bk_wobble_dust — lo-fi pitch wobble and vinyl crackle.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Old-record character. Wobble bends the pitch with a slow random walk,
 * so it feels warped and unsteady rather than periodically rotating like
 * a chorus or rotary speaker. Dust sprinkles sparse random clicks over
 * the wet signal for crackle. Great on keys, loops and anything that
 * should sound like it came off a worn record or tape. Mono in, mono out.
 *
 * Topology: a 12 ms delay tap swung by up to ±8 ms. Every 30 to 100 ms
 * the walk picks a new random target and the tap glides toward it with
 * a 200 ms time constant. Clicks arrive at random (probability per
 * second ∝ dust²) with random sign and size ∝ dust.
 *
 * Randomness comes from a per-instance generator (no global state), so
 * renders are repeatable: bk_wobble_dust_seed() picks the sequence and
 * reset restarts it.
 *
 * Crackles on silence: dust is noise added to the wet path, so with dust
 * above 0 (the default is 0.3) the unit makes sound even when its input
 * is silent. Its class carries BK_UNIT_SELF_NOISE. Set dust to 0 for a
 * pure wobble that stays silent on silence.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_wobble_dust_memory_size() for the size at your sample rate (8 KB
 * at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_wobble_dust_memory_size(48000.0f);
 *   bk_wobble_dust w;
 *   bk_wobble_dust_init(&w, 48000.0f, malloc(size), size);
 *   bk_wobble_dust_set_param(&w, BK_WOBBLE_DUST_WOBBLE, 0.8f);
 *   bk_wobble_dust_process(&w, buf, buf, n);
 */
#ifndef BEKKR_WOBBLE_DUST_H
#define BEKKR_WOBBLE_DUST_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_wobble_dust_param {
    BK_WOBBLE_DUST_WOBBLE = 0,  /* 0 .. 1, default 0.5: pitch warp depth */
    BK_WOBBLE_DUST_DUST,        /* 0 .. 1, default 0.3: crackle density/level */
    BK_WOBBLE_DUST_MIX,         /* 0 .. 1 (dry .. wet), default 0.6 */
    BK_WOBBLE_DUST_NUM_PARAMS
} bk_wobble_dust_param;

typedef struct bk_wobble_dust {
    float  params[BK_WOBBLE_DUST_NUM_PARAMS];
    double sample_rate;
    uint32_t seed;
    /* derived */
    double approach;      /* random-walk glide coefficient */
    double base_len;      /* samples */
    double swing_len;     /* samples at full wobble */
    double click_scale;   /* converts the 44.1 kHz click probability */
    /* state */
    float   *buf;
    int      buf_len;
    int      write;
    double   walk;        /* current offset, -1 .. 1 */
    double   target;      /* random-walk target */
    int      countdown;   /* samples until the next target */
    uint32_t rng;
} bk_wobble_dust;

size_t bk_wobble_dust_memory_size(float sample_rate);
bk_status bk_wobble_dust_init(bk_wobble_dust *w, float sample_rate, void *memory,
                              size_t memory_size);
/* Clears the delay line and restarts the random sequence. */
void  bk_wobble_dust_reset(bk_wobble_dust *w);
/* Seed the wobble and dust generator: the sequence restarts from `seed`
 * now and at every reset. 0 selects the default seed. */
void  bk_wobble_dust_seed(bk_wobble_dust *w, uint32_t seed);
void  bk_wobble_dust_set_param(bk_wobble_dust *w, int param, float value);
float bk_wobble_dust_get_param(const bk_wobble_dust *w, int param);
float bk_wobble_dust_tick(bk_wobble_dust *w, float in);
void  bk_wobble_dust_process(bk_wobble_dust *w, const float *in, float *out, int frames);

extern const bk_unit_class bk_wobble_dust_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_WOBBLE_DUST_H */
