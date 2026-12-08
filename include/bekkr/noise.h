/*
 * bk_noise — white, pink or brown noise.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A continuous noise source. White is bright and hissy, pink
 * (−3 dB/octave) is balanced like rain or surf, brown (−6 dB/octave) is
 * a deep rumble. Pair it with an envelope and VCA for percussive hits,
 * or run it through a filter for wind, breath and tuned-noise effects.
 * Generator: no input, mono output. It takes no notes.
 *
 * Topology: uniform white noise from a per-instance xorshift generator.
 * It restarts from its seed on every reset, so output is reproducible;
 * give instances different seeds (bk_noise_seed) to decorrelate them.
 * Pink: three parallel leaky integrators plus a direct term (an
 * "economy" pinking filter). Brown: one leaky integrator. Poles are
 * rescaled with the sample rate so the spectrum's corners hold; at
 * 44.1 kHz it is the original voicing. Output: white is full scale,
 * uniform in ±level (RMS 0.58 · level). Pink and brown have no hard
 * bound; they are scaled to the same RMS (about 0.19 · level) so their
 * peaks stay near ±level. Pink therefore sounds a little quieter than
 * white at the same level; for an exact match scale it in the host.
 *
 * References:
 *   P. Kellet, pink noise filter ("economy" version), music-dsp
 *   source code archive.
 *
 * Example:
 *   bk_noise n;
 *   bk_noise_init(&n, 48000.0f);
 *   bk_noise_set_param(&n, BK_NOISE_COLOR, BK_NOISE_BROWN);
 *   bk_noise_process(&n, out, frames);
 */
#ifndef BEKKR_NOISE_H
#define BEKKR_NOISE_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_noise_param {
    BK_NOISE_COLOR = 0,  /* enum bk_noise_color, default pink */
    BK_NOISE_LEVEL,      /* 0 .. 1, default 0.5 */
    BK_NOISE_NUM_PARAMS
} bk_noise_param;

typedef enum bk_noise_color {
    BK_NOISE_WHITE = 0,
    BK_NOISE_PINK,
    BK_NOISE_BROWN
} bk_noise_color;

typedef struct bk_noise {
    float  params[BK_NOISE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double pink_pole[3], pink_gain[3];
    double brown_pole, brown_gain;
    /* state */
    uint32_t seed, rng;
    double pink[3];
    double brown;
} bk_noise;

bk_status bk_noise_init(bk_noise *n, float sample_rate);
/* Clear the filters and restart the noise sequence from the seed. */
void  bk_noise_reset(bk_noise *n);
/* Seed the generator (0 = default). The sequence restarts from it now
 * and on every reset. */
void  bk_noise_seed(bk_noise *n, uint32_t seed);
void  bk_noise_set_param(bk_noise *n, int param, float value);
float bk_noise_get_param(const bk_noise *n, int param);
float bk_noise_tick(bk_noise *n);
void  bk_noise_process(bk_noise *n, float *out, int frames);

extern const bk_unit_class bk_noise_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_NOISE_H */
