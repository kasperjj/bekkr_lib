/*
 * bk_pitch_sequencer — 8-step pitch sequencer in semitones, with slides.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Eight semitone offsets (-12 .. +12) play in turn; the output is the
 * current offset in semitones, meant for a voice's `bend` or pitch
 * param: acid-style slides, octave jumps, riffs over a held note.
 * `glide` slides between steps over a time in seconds — exponential
 * (the default: a quick slide that settles into the note, like a
 * classic bass-line slide), linear or S-curve; 0 jumps. `length` uses
 * the first 1 .. 8 steps; `direction` plays them forward, backward,
 * ping-pong (end steps once each) or in random order.
 *
 * Advance: with `sync` = Notes (the default) every note_on (or
 * bk_pitch_sequencer_advance) moves to the next step, the first note
 * after a reset playing step 1 — so each played note gets the next
 * offset. With a division chosen, the sequencer runs on its own clock
 * at `tempo`, positioned on the beat grid (bk_pitch_sequencer_sync
 * follows a host transport); with `retrigger`, note_on then restarts
 * the pattern at step 1.
 *
 * Output: out, in semitones, -12 .. 12. Hosts with a matching "st"
 * param can apply it 1:1 (set_param), others scale it with
 * bk_param_modulate.
 *
 * Example — slides into an oscillator's bend:
 *   bk_pitch_sequencer q;
 *   bk_pitch_sequencer_init(&q, 48000.0f);
 *   bk_pitch_sequencer_set_param(&q, BK_PITCH_SEQUENCER_STEP_1 + 2, 12.0f);
 *   // on each note: bk_pitch_sequencer_advance(&q);
 *   bk_osc_set_param(&o, BK_OSC_BEND, bk_pitch_sequencer_tick(&q));
 */
#ifndef BEKKR_PITCH_SEQUENCER_H
#define BEKKR_PITCH_SEQUENCER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_PITCH_SEQUENCER_MAX_STEPS 8

typedef enum bk_pitch_sequencer_param {
    BK_PITCH_SEQUENCER_STEP_1 = 0,   /* st, int, -12 .. 12; defaults 0, 0, 12, 0, 7, 0, 3, -5 */
    BK_PITCH_SEQUENCER_STEP_8 = 7,   /* steps 1 .. 8 are params 0 .. 7 */
    BK_PITCH_SEQUENCER_LENGTH,       /* int, 1 .. 8, default 8 */
    BK_PITCH_SEQUENCER_DIRECTION,    /* enum bk_pitch_sequencer_direction, default forward */
    BK_PITCH_SEQUENCER_SYNC,         /* 0 = notes, 1.. = clock division as bk_lfo, default 0 */
    BK_PITCH_SEQUENCER_TEMPO,        /* BPM, 20 .. 300, default 120 */
    BK_PITCH_SEQUENCER_GLIDE,        /* s, 0 .. 2, default 0.06 */
    BK_PITCH_SEQUENCER_GLIDE_SHAPE,  /* enum bk_pitch_sequencer_glide_shape, default exponential */
    BK_PITCH_SEQUENCER_RETRIGGER,    /* bool, default 0: clocked: note_on restarts */
    BK_PITCH_SEQUENCER_NUM_PARAMS
} bk_pitch_sequencer_param;

typedef enum bk_pitch_sequencer_direction {
    BK_PITCH_SEQUENCER_FORWARD = 0,
    BK_PITCH_SEQUENCER_BACKWARD,
    BK_PITCH_SEQUENCER_PING_PONG,
    BK_PITCH_SEQUENCER_RANDOM
} bk_pitch_sequencer_direction;

typedef enum bk_pitch_sequencer_glide_shape {
    BK_PITCH_SEQUENCER_GLIDE_LINEAR = 0,
    BK_PITCH_SEQUENCER_GLIDE_EXP,
    BK_PITCH_SEQUENCER_GLIDE_SCURVE
} bk_pitch_sequencer_glide_shape;

typedef struct bk_pitch_sequencer {
    float    params[BK_PITCH_SEQUENCER_NUM_PARAMS];
    double   sample_rate;
    /* derived */
    double   beat_inc, step_beats, glide_inc;
    /* state */
    double   beat;
    double   count;       /* steps advanced (notes) / grid slot (clocked) */
    int      step;        /* current step index, 0 .. 7 */
    int      fresh;       /* notes mode: first note plays step 1 */
    double   from, t;     /* glide start value, glide progress 0 .. 1 */
    double   out;
    uint32_t seed, rng;
} bk_pitch_sequencer;

bk_status bk_pitch_sequencer_init(bk_pitch_sequencer *s, float sample_rate);
void  bk_pitch_sequencer_reset(bk_pitch_sequencer *s);
void  bk_pitch_sequencer_set_param(bk_pitch_sequencer *s, int param, float value);
float bk_pitch_sequencer_get_param(const bk_pitch_sequencer *s, int param);
void  bk_pitch_sequencer_seed(bk_pitch_sequencer *s, uint32_t seed);
/* Notes mode: move to the next step (what note_on does). */
void  bk_pitch_sequencer_advance(bk_pitch_sequencer *s);
/* Go back to step 1 (gliding from the current value). */
void  bk_pitch_sequencer_restart(bk_pitch_sequencer *s);
/* Clocked mode: jump the beat clock to `beat` (quarter notes). */
void  bk_pitch_sequencer_sync(bk_pitch_sequencer *s, double beat);
/* Current step index, 0 .. 7 (for displays). */
int   bk_pitch_sequencer_current_step(const bk_pitch_sequencer *s);
float bk_pitch_sequencer_tick(bk_pitch_sequencer *s);
void  bk_pitch_sequencer_process(bk_pitch_sequencer *s, float *out, int frames);

extern const bk_unit_class bk_pitch_sequencer_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PITCH_SEQUENCER_H */
