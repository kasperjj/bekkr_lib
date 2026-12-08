/*
 * Private helpers shared by the drum voices (kick, snare, hat, rim,
 * clap). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_DRUMS_SHARED_H
#define BEKKR_DRUMS_SHARED_H

#include <stdint.h>

#include "internal.h"

/* Envelopes below this level count as silent: the voice outputs 0 and
 * stops advancing its oscillators, filters and noise until retriggered. */
#define BK_DRUM_SILENT 0.0001

/* Trigger velocity, clamped to 0 .. 1 (NaN → 0). */
static inline double bk_drum_velocity(float v) {
    return (v > 0.0f) ? (v < 1.0f ? (double)v : 1.0) : 0.0;
}

/* Per-instance noise source (xorshift32), returning 31 bits like a
 * typical rand(). `*s` must be nonzero. */
static inline uint32_t bk_drum_rand(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x >> 1;
}

static inline uint32_t bk_drum_seed(uint32_t seed) {
    return seed ? seed : 0x9E3779B9u;
}

/* White noise in [-1, 1], quantized to 2001 steps (the voicing's noise). */
static inline double bk_drum_noise(uint32_t *s) {
    return ((double)(bk_drum_rand(s) % 2001u) - 1000.0) / 1000.0;
}

/* Gain for white noise that feeds a filter: keeps the filtered noise
 * level independent of the sample rate (white noise of fixed variance
 * spreads its power over sr/2, so the in-band level falls as sr rises).
 * 1 at the 44.1 kHz reference. */
static inline double bk_drum_noise_gain(double sample_rate) {
    return sqrt(sample_rate / BK_REF_RATE);
}

/* Upper limit for filter frequencies: 0.45 × the 44.1 kHz reference
 * rate (19845 Hz), so a filter peak sits at the same place at any
 * higher rate; also kept below 0.45 × the actual rate. */
static inline double bk_drum_max_hz(double sample_rate) {
    double cap = 0.45 * BK_REF_RATE;
    double nyq = 0.45 * sample_rate;
    return nyq < cap ? nyq : cap;
}

/* Trapezoidal (zero-delay-feedback) state-variable filter, one step.
 * g = tan(pi·f/sr), k = 1/Q. Returns band-pass in *v1, low-pass in *v2;
 * high-pass is x − k·v1 − v2. (A. Simper, "Solving the continuous SVF
 * equations using trapezoidal integration and equivalent currents",
 * technical paper.) */
typedef struct bk_drum_svf {
    double ic1, ic2;
} bk_drum_svf;

static inline void bk_drum_svf_tick(bk_drum_svf *f, double x, double g, double k,
                                    double *v1, double *v2) {
    double a1 = 1.0 / (1.0 + g * (g + k));
    double a2 = g * a1;
    double a3 = g * a2;
    double v3 = x - f->ic2;
    *v1 = a1 * f->ic1 + a2 * v3;
    *v2 = f->ic2 + a2 * f->ic1 + a3 * v3;
    f->ic1 = 2.0 * *v1 - f->ic1;
    f->ic2 = 2.0 * *v2 - f->ic2;
}

/* Sine with tanh drive: 0 = pure sine, 1 = driven near-square. */
static inline double bk_drum_shaped_sine(double phase, double shape) {
    double sine = sin(BK_TWO_PI * phase);
    double drive = 1.0 + shape * 8.0;
    return tanh(sine * drive) / tanh(drive);
}

#endif /* BEKKR_DRUMS_SHARED_H */
