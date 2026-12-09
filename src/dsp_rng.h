/*
 * Private: the one pseudo-random generator every unit uses.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * xorshift32 (G. Marsaglia, "Xorshift RNGs", J. Statistical Software
 * 8(14), 2003): tiny state, fast, plenty for audio noise and grain
 * scatter. State lives in the unit struct; units that expose
 * bk_<id>_seed() keep the seed alongside so reset can restart the
 * sequence.
 */
#ifndef BEKKR_DSP_RNG_H
#define BEKKR_DSP_RNG_H

#include <stdint.h>

/* Seed used when the caller passes 0 (xorshift's state must be nonzero). */
#define DSP_RNG_DEFAULT_SEED 0x9E3779B9u

static inline uint32_t dsp_rng_seed(uint32_t seed) {
    return seed ? seed : DSP_RNG_DEFAULT_SEED;
}

static inline uint32_t dsp_rng_u32(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* 0 .. 2^31 - 1, a drop-in for the classic rand() in `rand() % n` code. */
static inline int32_t dsp_rng_31(uint32_t *s) {
    return (int32_t)(dsp_rng_u32(s) >> 1);
}

/* Uniform in [0, 1). */
static inline double dsp_rng_unit(uint32_t *s) {
    return (double)(dsp_rng_u32(s) >> 8) * (1.0 / 16777216.0);
}

/* Uniform in [-1, 1). White noise. */
static inline double dsp_rng_bipolar(uint32_t *s) {
    return 2.0 * dsp_rng_unit(s) - 1.0;
}

#endif /* BEKKR_DSP_RNG_H */
