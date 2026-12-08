/*
 * bk_sub_osc — sub-bass oscillator that follows notes an octave down.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Adds weight under a bass line or lead: feed it the same notes and it
 * plays them one octave lower (or any whole number of octaves, see
 * `octave`). Shape morphs from a pure sine (clean, felt more than heard)
 * to a square (growly, audible on small speakers). A built-in fast
 * attack / soft release envelope opens on note_on and closes on
 * note_off, so it needs no external VCA and never clicks. Generator: no
 * input, mono output; silent until the first note.
 *
 * Topology: linear crossfade between a sine and a polyBLEP-corrected
 * square sharing one phase, times a one-pole attack/release envelope
 * (about 5 ms attack and 50 ms release time constants) and the level.
 * The phase only advances while the envelope is open.
 *
 * Notes are monophonic: note_on retunes (gliding if glide > 0) and opens
 * the envelope; a note_on while a note is held only changes pitch
 * (legato, no retrigger). Through the generic class, note_off closes
 * the envelope only for the note now playing; bk_sub_osc_note_off()
 * closes it whatever is playing. Velocity is ignored.
 *
 * References:
 *   V. Välimäki and A. Huovilainen, "Antialiasing oscillators in
 *   subtractive synthesis", IEEE Signal Processing Magazine 24(2), 2007.
 *
 * Example:
 *   bk_sub_osc s;
 *   bk_sub_osc_init(&s, 48000.0f);
 *   bk_sub_osc_set_param(&s, BK_SUB_OSC_SHAPE, 0.3f);
 *   bk_sub_osc_note_on(&s, bk_note_to_hz(45), 1.0f);  // sounds at A1
 *   bk_sub_osc_process(&s, out, n);
 *   bk_sub_osc_note_off(&s);
 */
#ifndef BEKKR_SUB_OSC_H
#define BEKKR_SUB_OSC_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_sub_osc_param {
    BK_SUB_OSC_SHAPE = 0,  /* 0 .. 1 (sine .. square), default 0 */
    BK_SUB_OSC_GLIDE,      /* s, 0 .. 1, default 0 (time constant) */
    BK_SUB_OSC_LEVEL,      /* 0 .. 1, default 0.8 */
    BK_SUB_OSC_BEND,       /* semitones, -12 .. 12, default 0 */
    BK_SUB_OSC_OCTAVE,     /* octaves, -3 .. 3, default -1: offset from the note */
    BK_SUB_OSC_NUM_PARAMS
} bk_sub_osc_param;

typedef struct bk_sub_osc {
    float  params[BK_SUB_OSC_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;   /* 0 = jump straight to target */
    double bend_mult;
    double atk_coef, rel_coef;
    /* state */
    double note_freq;    /* last note_on frequency (before octave offset) */
    double target;       /* note_freq shifted by octave; 0 = no note yet */
    double freq;         /* current (gliding) frequency */
    double phase;        /* 0 .. 1 */
    double env, env_target;
} bk_sub_osc;

bk_status bk_sub_osc_init(bk_sub_osc *s, float sample_rate);
/* Silence: close the envelope, forget the note, zero the phase. */
void  bk_sub_osc_reset(bk_sub_osc *s);
void  bk_sub_osc_set_param(bk_sub_osc *s, int param, float value);
float bk_sub_osc_get_param(const bk_sub_osc *s, int param);
/* Play `frequency` (shifted by the octave param) and open the envelope.
 * Velocity is ignored. */
void  bk_sub_osc_note_on(bk_sub_osc *s, float frequency, float velocity);
/* Close the envelope (soft release). */
void  bk_sub_osc_note_off(bk_sub_osc *s);
float bk_sub_osc_tick(bk_sub_osc *s);
void  bk_sub_osc_process(bk_sub_osc *s, float *out, int frames);
/* Nonzero while a note is held or its release is still above -80 dB. */
int   bk_sub_osc_active(const bk_sub_osc *s);

extern const bk_unit_class bk_sub_osc_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SUB_OSC_H */
