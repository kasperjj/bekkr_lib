/*
 * bk_tape — tape machine character for a stereo bus.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Saturation warmth, a softened top end and the slow pitch drift of a
 * worn transport, for the master bus or a stereo group. Drive adds
 * harmonic thickness (transparent at 0), tone sets the top-end cutoff
 * from fresh tape down to an old cassette, wow runs from a steady
 * transport to a tired warble: a blend of slow drift and random scrape,
 * so it wobbles like a machine rather than a vibrato pedal. Stereo in,
 * stereo out; both channels share one transport.
 *
 * Topology per channel: 2× oversampled, biased tanh (blended in by
 * drive) → one-pole lowpass → short delay line (4 ms) whose read tap is
 * moved by a 0.7 Hz wow sine plus "flutter" (a little 6 Hz sine and
 * mostly 8 Hz-lowpassed noise) → dry/wet mix. The saturation path has
 * one sample of latency, even at drive 0.
 *
 * Randomness: the scrape noise comes from a per-instance generator, so
 * renders are repeatable; bk_tape_seed() picks the sequence and reset
 * restarts it.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_tape_memory_size() (about 16 KB at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_tape_memory_size(48000.0f);
 *   bk_tape t;
 *   bk_tape_init(&t, 48000.0f, malloc(size), size);
 *   bk_tape_set_param(&t, BK_TAPE_WOW, 0.6f);
 *   bk_tape_process(&t, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_TAPE_H
#define BEKKR_TAPE_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_tape_param {
    BK_TAPE_DRIVE = 0,  /* 0 .. 1, default 0.3 */
    BK_TAPE_TONE,       /* Hz, 2000 .. 20000, default ~11247: top-end cutoff */
    BK_TAPE_WOW,        /* 0 .. 1, default 0.3: wow + flutter depth */
    BK_TAPE_MIX,        /* 0 .. 1 (dry .. wet), default 1 */
    BK_TAPE_NUM_PARAMS
} bk_tape_param;

typedef struct bk_tape {
    float  params[BK_TAPE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double drive_gain, bias, tb, inorm;
    double lp_alpha;
    double scrape_k, scrape_gain;
    double os_c[5];            /* decimation lowpass */
    /* state */
    float *buf_l, *buf_r;
    int    buf_len;
    int    write;
    double lp_l, lp_r;
    double wow_phase, flutter_phase;
    double os_x[2][3];         /* oversampler input history */
    double os_lp[2][2];        /* decimation lowpass state */
    double scrape;
    uint32_t seed, rng;
} bk_tape;

size_t bk_tape_memory_size(float sample_rate);
bk_status bk_tape_init(bk_tape *t, float sample_rate, void *memory, size_t memory_size);
void  bk_tape_reset(bk_tape *t);
/* Seed the scrape noise: the sequence restarts from `seed` now and at
 * every reset. 0 selects the default seed. */
void  bk_tape_seed(bk_tape *t, uint32_t seed);
void  bk_tape_set_param(bk_tape *t, int param, float value);
float bk_tape_get_param(const bk_tape *t, int param);
/* One stereo frame, in place. */
void  bk_tape_tick(bk_tape *t, float *l, float *r);
void  bk_tape_process(bk_tape *t, const float *in_l, const float *in_r,
                      float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_tape_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_TAPE_H */
