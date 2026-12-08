/*
 * bk_osc — basic anti-aliased oscillator: sine, triangle, saw, square.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The bread-and-butter oscillator. Saw and square use polyBLEP
 * correction, so they stay clean high up the keyboard. Frequency changes
 * can glide (portamento). Output peaks at ±1; scale it yourself before
 * summing several voices. Generator: no input, mono output.
 *
 * The oscillator runs continuously; gate it with an envelope or VCA.
 * Use bk_note_to_hz() to play MIDI notes. Through the generic class,
 * note_on sets the frequency (velocity is ignored; there is no gate).
 *
 * References:
 *   V. Välimäki and A. Huovilainen, "Antialiasing oscillators in
 *   subtractive synthesis", IEEE Signal Processing Magazine 24(2), 2007.
 *
 * Example:
 *   bk_osc o;
 *   bk_osc_init(&o, 48000.0f);
 *   bk_osc_set_param(&o, BK_OSC_WAVEFORM, BK_OSC_SAW);
 *   bk_osc_set_param(&o, BK_OSC_FREQUENCY, bk_note_to_hz(57));
 *   bk_osc_process(&o, out, n);
 */
#ifndef BEKKR_OSC_H
#define BEKKR_OSC_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_osc_param {
    BK_OSC_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440 */
    BK_OSC_WAVEFORM,       /* enum bk_osc_waveform, default sine */
    BK_OSC_GLIDE,          /* s, 0 .. 2, default 0 (time constant) */
    BK_OSC_DETUNE,         /* cents, -100 .. 100, default 0 */
    BK_OSC_BEND,           /* semitones, -12 .. 12, default 0 */
    BK_OSC_NUM_PARAMS
} bk_osc_param;

typedef enum bk_osc_waveform {
    BK_OSC_SINE = 0,
    BK_OSC_TRIANGLE,
    BK_OSC_SAW,
    BK_OSC_SQUARE
} bk_osc_waveform;

typedef struct bk_osc {
    float  params[BK_OSC_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;   /* 1 = jump straight to target */
    double pitch_mult;   /* detune × bend */
    /* state */
    double freq;         /* current (gliding) frequency */
    double phase;        /* 0 .. 1 */
} bk_osc;

bk_status bk_osc_init(bk_osc *o, float sample_rate);
/* Zero the phase and snap the current frequency to the target. */
void  bk_osc_reset(bk_osc *o);
void  bk_osc_set_param(bk_osc *o, int param, float value);
float bk_osc_get_param(const bk_osc *o, int param);
float bk_osc_tick(bk_osc *o);
void  bk_osc_process(bk_osc *o, float *out, int frames);

extern const bk_unit_class bk_osc_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_OSC_H */
