/*
 * bk_morph_osc — oscillator with a continuous waveform morph.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * One phase, four waveforms, and a `shape` control that slides smoothly
 * between neighbours: 0 sine, 1 triangle, 2 saw, 3 square. Fractional
 * values crossfade the two nearest waves (1.5 is half triangle, half
 * saw), so shape can be swept or modulated for a timbre that brightens
 * from flute-like to buzzy to hollow. The waves are phase-aligned (each
 * starts its cycle at its minimum), so the crossfades stay full-bodied
 * instead of cancelling. Generator: no input, mono output, always
 * running (put a VCA and envelope after it for notes).
 *
 * Notes: note_on sets the frequency. When a note is already held the
 * frequency glides over `glide` (legato portamento); a note on a free
 * oscillator jumps straight to its pitch, so chords and first notes
 * never swoop in from the previous pitch. note_off(f) frees the
 * oscillator when f is the held note; it keeps running either way.
 * Setting `frequency` directly always glides.
 *
 * `drift` detunes each instance by a fixed random amount between half
 * and all of `drift` cents, up or down, chosen from its seed. In a
 * bk_poly every voice is seeded differently, so a chord gets the gentle
 * beating of slightly mistuned analog voices; seed 0 picks the default.
 *
 * Topology: naive triangle and sine, polyBLEP-corrected saw and square
 * (correction scaled by each wave's share of the mix).
 *
 * References:
 *   V. Välimäki and A. Huovilainen, "Antialiasing oscillators in
 *   subtractive synthesis", IEEE Signal Processing Magazine 24(2), 2007.
 *
 * Example:
 *   bk_morph_osc o;
 *   bk_morph_osc_init(&o, 48000.0f);
 *   bk_morph_osc_set_param(&o, BK_MORPH_OSC_SHAPE, 1.5f);   // tri/saw
 *   bk_morph_osc_note_on(&o, bk_note_to_hz(57), 1.0f);
 *   bk_morph_osc_process(&o, out, n);
 */
#ifndef BEKKR_MORPH_OSC_H
#define BEKKR_MORPH_OSC_H

#include <stdint.h>
#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_morph_osc_param {
    BK_MORPH_OSC_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440 */
    BK_MORPH_OSC_SHAPE,          /* 0 .. 3, default 2 (saw): sine, triangle, saw, square */
    BK_MORPH_OSC_GLIDE,          /* s, 0 .. 2, default 0 (time constant) */
    BK_MORPH_OSC_DETUNE,         /* cents, -100 .. 100, default 0 */
    BK_MORPH_OSC_DRIFT,          /* cents, 0 .. 50, default 0: random per-instance detune */
    BK_MORPH_OSC_BEND,           /* semitones, -12 .. 12, default 0 */
    BK_MORPH_OSC_NUM_PARAMS
} bk_morph_osc_param;

typedef struct bk_morph_osc {
    float  params[BK_MORPH_OSC_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;   /* 0 = jump straight to target */
    double pitch_mult;   /* detune × drift × bend */
    double drift_unit;   /* -1 .. -0.5 or 0.5 .. 1, from the seed */
    /* state */
    uint32_t seed;
    float  note;         /* held note, 0 if none */
    double freq;         /* current (gliding) frequency */
    double phase;        /* 0 .. 1 */
} bk_morph_osc;

bk_status bk_morph_osc_init(bk_morph_osc *o, float sample_rate);
/* Zero the phase, forget the held note, snap to the target frequency. */
void  bk_morph_osc_reset(bk_morph_osc *o);
/* Choose the drift direction and amount (0 = default seed). */
void  bk_morph_osc_seed(bk_morph_osc *o, uint32_t seed);
void  bk_morph_osc_set_param(bk_morph_osc *o, int param, float value);
float bk_morph_osc_get_param(const bk_morph_osc *o, int param);
/* Play `frequency` Hz: glide if a note is held, else jump. Velocity is
 * ignored. */
void  bk_morph_osc_note_on(bk_morph_osc *o, float frequency, float velocity);
/* Free the oscillator (the next note jumps instead of gliding). */
void  bk_morph_osc_note_off(bk_morph_osc *o);
float bk_morph_osc_tick(bk_morph_osc *o);
void  bk_morph_osc_process(bk_morph_osc *o, float *out, int frames);

extern const bk_unit_class bk_morph_osc_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MORPH_OSC_H */
