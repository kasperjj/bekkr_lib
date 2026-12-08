/*
 * bk_ring_modulator — ring modulator with a built-in carrier.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Multiplies the input by an internal carrier oscillator (sine,
 * triangle, saw or square). Sub-audio carrier frequencies give tremolo
 * and choppy amplitude modulation; audio-rate frequencies give the
 * classic clangorous, bell-like sum-and-difference tones. Modulate the
 * frequency with an LFO for sweeping textures. Mono in, mono out.
 *
 * The carrier frequency is a param only; the unit takes no notes. To
 * track a keyboard, set BK_RING_MODULATOR_FREQUENCY from
 * bk_note_to_hz().
 *
 * Topology: naive sine and triangle carriers, polyBLEP-corrected saw
 * and square so audio-rate carriers don't alias before the
 * multiplication smears it across the spectrum. Output is
 * dry·(1 − mix) + dry·carrier·mix.
 *
 * References:
 *   V. Välimäki and A. Huovilainen, "Antialiasing oscillators in
 *   subtractive synthesis", IEEE Signal Processing Magazine 24(2), 2007.
 *
 * Example:
 *   bk_ring_modulator m;
 *   bk_ring_modulator_init(&m, 48000.0f);
 *   bk_ring_modulator_set_param(&m, BK_RING_MODULATOR_FREQUENCY, 440.0f);
 *   bk_ring_modulator_process(&m, buf, buf, n);
 */
#ifndef BEKKR_RING_MODULATOR_H
#define BEKKR_RING_MODULATOR_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_ring_modulator_param {
    BK_RING_MODULATOR_FREQUENCY = 0,  /* Hz, 0.5 .. 5000, default 191.27 */
    BK_RING_MODULATOR_WAVEFORM,       /* enum bk_ring_modulator_waveform, default sine */
    BK_RING_MODULATOR_MIX,            /* 0 .. 1 (dry .. ring), default 1 */
    BK_RING_MODULATOR_NUM_PARAMS
} bk_ring_modulator_param;

typedef enum bk_ring_modulator_waveform {
    BK_RING_MODULATOR_SINE = 0,
    BK_RING_MODULATOR_TRIANGLE,
    BK_RING_MODULATOR_SAW,
    BK_RING_MODULATOR_SQUARE
} bk_ring_modulator_waveform;

typedef struct bk_ring_modulator {
    float  params[BK_RING_MODULATOR_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double dt;      /* carrier phase increment */
    int    shape;
    /* state */
    double phase;   /* 0 .. 1 */
} bk_ring_modulator;

bk_status bk_ring_modulator_init(bk_ring_modulator *m, float sample_rate);
void  bk_ring_modulator_reset(bk_ring_modulator *m);
void  bk_ring_modulator_set_param(bk_ring_modulator *m, int param, float value);
float bk_ring_modulator_get_param(const bk_ring_modulator *m, int param);
float bk_ring_modulator_tick(bk_ring_modulator *m, float in);
void  bk_ring_modulator_process(bk_ring_modulator *m, const float *in, float *out, int frames);

extern const bk_unit_class bk_ring_modulator_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_RING_MODULATOR_H */
