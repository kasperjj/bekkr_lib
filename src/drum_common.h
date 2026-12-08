/*
 * Private helpers shared by the drum voices (kick, snare, hat, rim,
 * clap). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   BK_DRUM_SILENT        envelope level treated as silence
 *   bk_drum_velocity      clamp a trigger velocity to 0 .. 1
 *   bk_drum_noise         the voicing's quantized white noise
 *   bk_drum_noise_gain    sample-rate compensation for filtered noise
 *   bk_drum_max_hz        filter-frequency ceiling
 *   bk_drum_shaped_sine   sine with tanh drive toward a square
 */
#ifndef BEKKR_DRUM_COMMON_H
#define BEKKR_DRUM_COMMON_H

#include "internal.h"
#include "dsp_rng.h"

/* Envelopes below this level count as silent: the voice outputs 0 and
 * stops advancing its oscillators, filters and noise until retriggered. */
#define BK_DRUM_SILENT 0.0001

/* Trigger velocity, clamped to 0 .. 1 (NaN → 0). */
static inline double bk_drum_velocity(float v) {
    return (v > 0.0f) ? (v < 1.0f ? (double)v : 1.0) : 0.0;
}

/* White noise in [-1, 1], quantized to 2001 steps (the voicing's noise). */
static inline double bk_drum_noise(uint32_t *rng) {
    return ((double)(dsp_rng_31(rng) % 2001) - 1000.0) / 1000.0;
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

/* Sine with tanh drive: 0 = pure sine, 1 = driven near-square. */
static inline double bk_drum_shaped_sine(double phase, double shape) {
    double sine = sin(BK_TWO_PI * phase);
    double drive = 1.0 + shape * 8.0;
    return tanh(sine * drive) / tanh(drive);
}

#endif /* BEKKR_DRUM_COMMON_H */
