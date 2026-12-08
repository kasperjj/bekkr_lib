/*
 * bk_formant_osc — vowel formant oscillator ("talking" synth).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A buzzy source shaped by three vocal-tract resonances so it sings a
 * vowel: ah, eh, ee, oh or oo. Morph glides toward the next vowel in
 * that list, so modulating it with an LFO or envelope makes the synth
 * talk ("ah-eh", "oh-oo"). Resonance narrows the formant peaks, from
 * open and breathy to sharp and vocal. Generator: no input, mono output.
 *
 * Topology: a polyBLEP saw at the note frequency feeds three parallel
 * bandpass state-variable filters at F1/F2/F3 of the chosen vowel
 * (linearly interpolated toward the next vowel by morph), weighted
 * 1, 0.7, 0.4. Each bandpass is normalised by its Q, so its peak gain
 * stays near 1 at any resonance. Because the bands pass only a slice
 * of the saw's energy the output is fairly quiet: peaks of roughly
 * 0.1 .. 0.5 depending on vowel, pitch and resonance.
 *
 * The oscillator runs continuously; gate it with an envelope or VCA.
 * Through the generic class, note_on sets the frequency (velocity is
 * ignored; there is no gate).
 *
 * References:
 *   V. Välimäki and A. Huovilainen, "Antialiasing oscillators in
 *   subtractive synthesis", IEEE Signal Processing Magazine 24(2), 2007.
 *   V. Zavalishin, "The Art of VA Filter Design", 2012.
 *
 * Example:
 *   bk_formant_osc f;
 *   bk_formant_osc_init(&f, 48000.0f);
 *   bk_formant_osc_set_param(&f, BK_FORMANT_OSC_VOWEL, BK_FORMANT_OSC_OH);
 *   bk_formant_osc_note_on(&f, bk_note_to_hz(48), 1.0f);
 *   for (int i = 0; i < n; i++) {
 *       bk_formant_osc_set_param(&f, BK_FORMANT_OSC_MORPH, 0.5f + 0.5f * lfo[i]);
 *       out[i] = bk_formant_osc_tick(&f);
 *   }
 */
#ifndef BEKKR_FORMANT_OSC_H
#define BEKKR_FORMANT_OSC_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_formant_osc_param {
    BK_FORMANT_OSC_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440 */
    BK_FORMANT_OSC_VOWEL,          /* enum bk_formant_osc_vowel, default ah */
    BK_FORMANT_OSC_MORPH,          /* 0 .. 1, default 0: toward the next vowel */
    BK_FORMANT_OSC_RESONANCE,      /* 0 .. 1, default 0.5: formant Q 5 .. 30 */
    BK_FORMANT_OSC_BEND,           /* semitones, -12 .. 12, default 0 */
    BK_FORMANT_OSC_NUM_PARAMS
} bk_formant_osc_param;

typedef enum bk_formant_osc_vowel {
    BK_FORMANT_OSC_AH = 0,
    BK_FORMANT_OSC_EH,
    BK_FORMANT_OSC_EE,
    BK_FORMANT_OSC_OH,
    BK_FORMANT_OSC_OO
} bk_formant_osc_vowel;

typedef struct bk_formant_osc {
    float  params[BK_FORMANT_OSC_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double g[3];          /* SVF cutoff (prewarped) per formant */
    double inv_q;
    double bend_mult;
    /* state */
    double phase;         /* 0 .. 1 */
    double ic1[3], ic2[3];
} bk_formant_osc;

bk_status bk_formant_osc_init(bk_formant_osc *f, float sample_rate);
/* Zero the phase and the filter states. */
void  bk_formant_osc_reset(bk_formant_osc *f);
void  bk_formant_osc_set_param(bk_formant_osc *f, int param, float value);
float bk_formant_osc_get_param(const bk_formant_osc *f, int param);
/* Set the frequency. Velocity is ignored. */
void  bk_formant_osc_note_on(bk_formant_osc *f, float frequency, float velocity);
float bk_formant_osc_tick(bk_formant_osc *f);
void  bk_formant_osc_process(bk_formant_osc *f, float *out, int frames);

extern const bk_unit_class bk_formant_osc_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_FORMANT_OSC_H */
