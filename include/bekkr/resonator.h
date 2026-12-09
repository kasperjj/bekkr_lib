/*
 * bk_resonator — tuned band-pass that plays notes.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A two-pole resonant band-pass whose centre follows notes: feed it
 * noise and it whistles, breathes or hums at the played pitch; feed it
 * audio and it picks out (and rings at) that pitch. `q` runs from wide
 * and breathy (1–2) through a resonant whisper (8) to a narrow,
 * almost sine-like whistle (64). The output is scaled by 1/sqrt(Q)
 * (relative to the classic peak-gain-Q band-pass), so broadband noise
 * keeps roughly the same loudness as q changes; a sine at the centre
 * comes out sqrt(Q) times louder.
 *
 * Unlike a filter's cutoff, the centre is meant to be played: note_on
 * sets it, gliding over `glide` when a note is held (legato) and jumping
 * otherwise; note_off(f) frees the resonator if f is the held note.
 * Setting `frequency` directly always glides. Several resonators on one
 * noise source (or one per bk_poly voice) make tuned noise chords.
 *
 * Topology: zero-delay-feedback (topology-preserving transform)
 * state-variable filter, band-pass output, coefficients recomputed
 * while gliding. The centre is capped at 0.45 × the sample rate.
 *
 * References:
 *   A. Simper, "Linear trap integrated state variable filter",
 *   Cytomic technical paper, 2013.
 *
 * Example:
 *   bk_resonator r;
 *   bk_resonator_init(&r, 48000.0f);
 *   bk_resonator_set_param(&r, BK_RESONATOR_Q, 30.0f);
 *   bk_resonator_note_on(&r, bk_note_to_hz(69), 1.0f);
 *   for (int i = 0; i < n; i++) out[i] = bk_resonator_tick(&r, noise[i]);
 */
#ifndef BEKKR_RESONATOR_H
#define BEKKR_RESONATOR_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_resonator_param {
    BK_RESONATOR_FREQUENCY = 0,  /* Hz, 20 .. 20000, default 440: centre */
    BK_RESONATOR_Q,              /* 0.5 .. 64, default 8: narrowness */
    BK_RESONATOR_GLIDE,          /* s, 0 .. 2, default 0 (time constant) */
    BK_RESONATOR_NUM_PARAMS
} bk_resonator_param;

typedef struct bk_resonator {
    float  params[BK_RESONATOR_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;     /* 0 = jump straight to target */
    double k, out_gain;    /* 1/Q, 1/sqrt(Q) */
    double a1, a2, a3;     /* for `coef_freq` */
    double coef_freq;      /* centre the coefficients were computed for */
    /* state */
    float  note;           /* held note, 0 if none */
    double freq;           /* current (gliding) centre */
    double ic1, ic2;
} bk_resonator;

bk_status bk_resonator_init(bk_resonator *r, float sample_rate);
/* Clear the filter, forget the held note, snap to the target centre. */
void  bk_resonator_reset(bk_resonator *r);
void  bk_resonator_set_param(bk_resonator *r, int param, float value);
float bk_resonator_get_param(const bk_resonator *r, int param);
/* Tune to `frequency` Hz: glide if a note is held, else jump. Velocity
 * is ignored. */
void  bk_resonator_note_on(bk_resonator *r, float frequency, float velocity);
/* Free the resonator (the next note jumps instead of gliding). */
void  bk_resonator_note_off(bk_resonator *r);
float bk_resonator_tick(bk_resonator *r, float in);
void  bk_resonator_process(bk_resonator *r, const float *in, float *out, int frames);

extern const bk_unit_class bk_resonator_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_RESONATOR_H */
