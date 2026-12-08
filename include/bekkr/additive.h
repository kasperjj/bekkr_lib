/*
 * bk_additive — additive oscillator: up to 16 sine harmonics.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Builds a tone from its overtones. Count picks how many harmonics
 * sound; tilt sets how fast they fall off (−18 dB/octave is mellow and
 * fundamental-heavy, −6 is saw-like, 0 is flat and buzzy); evenness
 * scales the even harmonics (0 = odd-only, hollow like a square or a
 * clarinet; 1 = the full series, saw or organ-like). Clean at any
 * pitch: harmonics fade out as they approach Nyquist. Generator: no
 * input, mono output; peaks stay within about ±1.
 *
 * Topology: sum over k = 1 .. count of a_k · sin(2π·k·φ), one shared
 * phase. a_k = k^(tilt / 6.02) with even k scaled by evenness, then the
 * set is normalised to sum to 1. Harmonics in the top 10 % below
 * Nyquist are tapered, those above are dropped.
 *
 * The oscillator runs continuously; gate it with an envelope or VCA.
 * Through the generic class, note_on sets the frequency (velocity is
 * ignored; there is no gate). Changing count, tilt or evenness
 * recomputes the 16 amplitudes (a few pow() calls).
 *
 * Example:
 *   bk_additive a;
 *   bk_additive_init(&a, 48000.0f);
 *   bk_additive_set_param(&a, BK_ADDITIVE_EVENNESS, 0.0f);   // hollow
 *   bk_additive_note_on(&a, bk_note_to_hz(60), 1.0f);
 *   bk_additive_process(&a, out, n);
 */
#ifndef BEKKR_ADDITIVE_H
#define BEKKR_ADDITIVE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_additive_param {
    BK_ADDITIVE_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440 */
    BK_ADDITIVE_COUNT,          /* harmonics, 1 .. 16, default 8 */
    BK_ADDITIVE_TILT,           /* dB/octave, -18.06 .. 0, default -6.02 */
    BK_ADDITIVE_EVENNESS,       /* 0 .. 1, default 1: even-harmonic level */
    BK_ADDITIVE_BEND,           /* semitones, -12 .. 12, default 0 */
    BK_ADDITIVE_NUM_PARAMS
} bk_additive_param;

#define BK_ADDITIVE_MAX_HARMONICS 16

typedef struct bk_additive {
    float  params[BK_ADDITIVE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    float  amps[BK_ADDITIVE_MAX_HARMONICS];   /* normalised harmonic levels */
    int    count;
    double bend_mult;
    /* state */
    double phase;                             /* 0 .. 1 */
} bk_additive;

bk_status bk_additive_init(bk_additive *a, float sample_rate);
/* Zero the phase. */
void  bk_additive_reset(bk_additive *a);
void  bk_additive_set_param(bk_additive *a, int param, float value);
float bk_additive_get_param(const bk_additive *a, int param);
/* Set the frequency. Velocity is ignored. */
void  bk_additive_note_on(bk_additive *a, float frequency, float velocity);
float bk_additive_tick(bk_additive *a);
void  bk_additive_process(bk_additive *a, float *out, int frames);

extern const bk_unit_class bk_additive_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ADDITIVE_H */
