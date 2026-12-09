/*
 * bk_saw_stack — seven detuned saws stacked into one thick voice.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The big trance/anthem lead and pad sound: a centre saw at the played
 * pitch with three voices spread symmetrically above and three below.
 * Detune sets how wide the spread is (0 = unison, 75 cents = the edge
 * voices sit three quarters of a semitone out); mix brings the side
 * voices in, from a single clean saw at 0 to the full shimmering
 * ensemble at 1. Glide slews pitch between notes, bend shifts the whole
 * stack. Generator: no input, mono output.
 *
 * Topology: seven polyBLEP-corrected saws. Side voices sit at ±1, ±2, ±3
 * detune steps (one step = detune / 3) with fixed levels 0.8, 0.6, 0.5
 * scaled by mix; the centre voice is always at full level. Voices start
 * at evenly spaced phases so the stack is decorrelated from the first
 * sample. The sum is scaled by 1/4, so peaks stay around ±1.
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
 *   bk_saw_stack s;
 *   bk_saw_stack_init(&s, 48000.0f);
 *   bk_saw_stack_note_on(&s, bk_note_to_hz(57), 1.0f);
 *   bk_saw_stack_process(&s, out, n);
 */
#ifndef BEKKR_SAW_STACK_H
#define BEKKR_SAW_STACK_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_saw_stack_param {
    BK_SAW_STACK_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440 */
    BK_SAW_STACK_DETUNE,         /* cents, 0 .. 75, default 26.25: offset of the outermost voices */
    BK_SAW_STACK_MIX,            /* 0 .. 1, default 0.7: side-voice level */
    BK_SAW_STACK_GLIDE,          /* s, 0 .. 2, default 0 (time constant) */
    BK_SAW_STACK_BEND,           /* semitones, -12 .. 12, default 0 */
    BK_SAW_STACK_NUM_PARAMS
} bk_saw_stack_param;

#define BK_SAW_STACK_VOICES 7

typedef struct bk_saw_stack {
    float  params[BK_SAW_STACK_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;                       /* 0 = jump straight to target */
    double voice_mult[BK_SAW_STACK_VOICES];   /* per-voice detune ratio */
    double voice_level[BK_SAW_STACK_VOICES];
    double bend_mult;
    /* state */
    double freq;                             /* current (gliding) frequency */
    double phase[BK_SAW_STACK_VOICES];        /* 0 .. 1 */
} bk_saw_stack;

bk_status bk_saw_stack_init(bk_saw_stack *s, float sample_rate);
/* Re-seed the voice phases and snap the frequency to the target. */
void  bk_saw_stack_reset(bk_saw_stack *s);
void  bk_saw_stack_set_param(bk_saw_stack *s, int param, float value);
float bk_saw_stack_get_param(const bk_saw_stack *s, int param);
/* Set the frequency (glides if glide > 0). Velocity is ignored. */
void  bk_saw_stack_note_on(bk_saw_stack *s, float frequency, float velocity);
float bk_saw_stack_tick(bk_saw_stack *s);
void  bk_saw_stack_process(bk_saw_stack *s, float *out, int frames);

extern const bk_unit_class bk_saw_stack_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SAW_STACK_H */
