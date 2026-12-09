/*
 * bk_fm_osc — sustained two-operator FM oscillator.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A sine carrier whose phase is modulated by a second sine running at
 * `ratio` × the carrier frequency:
 *
 *   out = sin(2π·φc + index · sin(2π·φm)),   fm = ratio · fc
 *
 * Integer ratios give harmonic, organ- and electric-piano-like spectra;
 * half-integer and irrational ratios (1.5, 2.5, 3.5, 1.41) give the
 * inharmonic shimmer of bells and struck metal. `index` is the peak
 * phase deviation in radians: 0 is a pure sine, 2–4 bright, 6–8 harsh.
 * Unlike bk_fm_voice there is no built-in envelope: it sounds
 * continuously, for drones and chord pads, and you shape notes with a
 * VCA and envelope (or modulate `index` from one for evolving brightness,
 * as Chowning did).
 *
 * Generator: no input, mono output. Notes work as in bk_morph_osc:
 * note_on glides (over `glide`) when a note is held and jumps otherwise;
 * note_off(f) frees the oscillator if f is the held note. Setting
 * `frequency` directly always glides. The modulator keeps the ratio
 * while gliding.
 *
 * References:
 *   J. M. Chowning, "The synthesis of complex audio spectra by means of
 *   frequency modulation", J. Audio Eng. Soc. 21(7), 1973.
 *
 * Example:
 *   bk_fm_osc o;
 *   bk_fm_osc_init(&o, 48000.0f);
 *   bk_fm_osc_set_param(&o, BK_FM_OSC_RATIO, 3.5f);
 *   bk_fm_osc_set_param(&o, BK_FM_OSC_INDEX, 2.5f);
 *   bk_fm_osc_note_on(&o, bk_note_to_hz(72), 1.0f);
 *   bk_fm_osc_process(&o, out, n);
 */
#ifndef BEKKR_FM_OSC_H
#define BEKKR_FM_OSC_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_fm_osc_param {
    BK_FM_OSC_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440: carrier */
    BK_FM_OSC_RATIO,          /* 0.25 .. 16, default 2: modulator / carrier */
    BK_FM_OSC_INDEX,          /* radians, 0 .. 8, default 4: modulation depth */
    BK_FM_OSC_GLIDE,          /* s, 0 .. 2, default 0 (time constant) */
    BK_FM_OSC_DETUNE,         /* cents, -100 .. 100, default 0 */
    BK_FM_OSC_NUM_PARAMS
} bk_fm_osc_param;

typedef struct bk_fm_osc {
    float  params[BK_FM_OSC_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;   /* 0 = jump straight to target */
    double pitch_mult;
    /* state */
    float  note;         /* held note, 0 if none */
    double freq;         /* current (gliding) carrier frequency */
    double car_phase, mod_phase;   /* 0 .. 1 */
} bk_fm_osc;

bk_status bk_fm_osc_init(bk_fm_osc *o, float sample_rate);
/* Zero the phases, forget the held note, snap to the target frequency. */
void  bk_fm_osc_reset(bk_fm_osc *o);
void  bk_fm_osc_set_param(bk_fm_osc *o, int param, float value);
float bk_fm_osc_get_param(const bk_fm_osc *o, int param);
/* Play `frequency` Hz: glide if a note is held, else jump. Velocity is
 * ignored. */
void  bk_fm_osc_note_on(bk_fm_osc *o, float frequency, float velocity);
/* Free the oscillator (the next note jumps instead of gliding). */
void  bk_fm_osc_note_off(bk_fm_osc *o);
float bk_fm_osc_tick(bk_fm_osc *o);
void  bk_fm_osc_process(bk_fm_osc *o, float *out, int frames);

extern const bk_unit_class bk_fm_osc_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_FM_OSC_H */
