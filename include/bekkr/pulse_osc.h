/*
 * bk_pulse_osc — variable-width pulse oscillator (PWM).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The pulse wave of classic analog polysynths. Sweep width slowly with
 * an LFO for the chorus-like pulse-width-modulation shimmer used on
 * strings and pads, or set a fixed duty cycle: 0.5 is a hollow square,
 * narrow pulses (0.1, 0.9) are thin and nasal. Glide, detune and bend
 * as on the basic oscillator. Generator: no input, mono output; peaks
 * at ±1.
 *
 * Topology: naive pulse (high for the first `width` of the cycle) with
 * polyBLEP corrections on both the rising edge at phase 0 and the
 * falling edge at phase = width.
 *
 * The oscillator runs continuously; gate it with an envelope or VCA.
 * Through the generic class, note_on sets the frequency (velocity is
 * ignored; there is no gate).
 *
 * References:
 *   V. Välimäki and A. Huovilainen, "Antialiasing oscillators in
 *   subtractive synthesis", IEEE Signal Processing Magazine 24(2), 2007.
 *
 * Example:
 *   bk_pulse_osc o;
 *   bk_pulse_osc_init(&o, 48000.0f);
 *   bk_pulse_osc_note_on(&o, bk_note_to_hz(57), 1.0f);
 *   for (int i = 0; i < n; i++) {
 *       bk_pulse_osc_set_param(&o, BK_PULSE_OSC_WIDTH, 0.5f + 0.4f * lfo[i]);
 *       out[i] = bk_pulse_osc_tick(&o);
 *   }
 */
#ifndef BEKKR_PULSE_OSC_H
#define BEKKR_PULSE_OSC_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_pulse_osc_param {
    BK_PULSE_OSC_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440 */
    BK_PULSE_OSC_WIDTH,          /* 0.01 .. 0.99, default 0.5: duty cycle */
    BK_PULSE_OSC_GLIDE,          /* s, 0 .. 2, default 0 (time constant) */
    BK_PULSE_OSC_DETUNE,         /* cents, -100 .. 100, default 0 */
    BK_PULSE_OSC_BEND,           /* semitones, -12 .. 12, default 0 */
    BK_PULSE_OSC_NUM_PARAMS
} bk_pulse_osc_param;

typedef struct bk_pulse_osc {
    float  params[BK_PULSE_OSC_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;   /* 0 = jump straight to target */
    double detune_mult, bend_mult;
    /* state */
    double freq;         /* current (gliding) frequency */
    double phase;        /* 0 .. 1 */
} bk_pulse_osc;

bk_status bk_pulse_osc_init(bk_pulse_osc *o, float sample_rate);
/* Zero the phase and snap the current frequency to the target. */
void  bk_pulse_osc_reset(bk_pulse_osc *o);
void  bk_pulse_osc_set_param(bk_pulse_osc *o, int param, float value);
float bk_pulse_osc_get_param(const bk_pulse_osc *o, int param);
/* Set the frequency (glides if glide > 0). Velocity is ignored. */
void  bk_pulse_osc_note_on(bk_pulse_osc *o, float frequency, float velocity);
float bk_pulse_osc_tick(bk_pulse_osc *o);
void  bk_pulse_osc_process(bk_pulse_osc *o, float *out, int frames);

extern const bk_unit_class bk_pulse_osc_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PULSE_OSC_H */
