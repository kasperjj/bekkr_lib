/*
 * bk_phase_distortion — phase distortion oscillator.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A sine read through a bent phase ramp. At amount 0 it is a pure sine;
 * turning amount up pushes the shape toward a saw, a square or a narrow
 * pulse depending on `shape`, brightening the tone much like opening a
 * filter but with its own glassy, slightly digital character. Sweep
 * amount with an envelope or LFO for wah-like timbre moves. Glide,
 * detune and bend as on the basic oscillator. Generator: no input, mono
 * output; peaks at ±1.
 *
 * Topology: linear phase accumulator → piecewise-linear phase warp →
 * sin(2π · warped phase). Saw: the half-cycle breakpoint slides toward
 * the start. Square: the phase holds at the peak and trough. Pulse: the
 * first half of the cycle is compressed. No anti-aliasing: at high
 * amounts the corners alias at high pitches, part of the sound.
 *
 * The oscillator runs continuously; gate it with an envelope or VCA.
 * Through the generic class, note_on sets the frequency (velocity is
 * ignored; there is no gate).
 *
 * Example:
 *   bk_phase_distortion o;
 *   bk_phase_distortion_init(&o, 48000.0f);
 *   bk_phase_distortion_set_param(&o, BK_PHASE_DISTORTION_SHAPE, BK_PHASE_DISTORTION_SQUARE);
 *   bk_phase_distortion_note_on(&o, bk_note_to_hz(48), 1.0f);
 *   bk_phase_distortion_process(&o, out, n);
 */
#ifndef BEKKR_PHASE_DISTORTION_H
#define BEKKR_PHASE_DISTORTION_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_phase_distortion_param {
    BK_PHASE_DISTORTION_FREQUENCY = 0,  /* Hz, 1 .. 20000, default 440 */
    BK_PHASE_DISTORTION_SHAPE,          /* enum bk_phase_distortion_shape, default saw */
    BK_PHASE_DISTORTION_AMOUNT,         /* 0 .. 1, default 0.6 */
    BK_PHASE_DISTORTION_GLIDE,          /* s, 0 .. 2, default 0 (time constant) */
    BK_PHASE_DISTORTION_DETUNE,         /* cents, -100 .. 100, default 0 */
    BK_PHASE_DISTORTION_BEND,           /* semitones, -12 .. 12, default 0 */
    BK_PHASE_DISTORTION_NUM_PARAMS
} bk_phase_distortion_param;

typedef enum bk_phase_distortion_shape {
    BK_PHASE_DISTORTION_SAW = 0,
    BK_PHASE_DISTORTION_SQUARE,
    BK_PHASE_DISTORTION_PULSE
} bk_phase_distortion_shape;

typedef struct bk_phase_distortion {
    float  params[BK_PHASE_DISTORTION_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double glide_coef;   /* 0 = jump straight to target */
    double detune_mult, bend_mult;
    /* state */
    double freq;         /* current (gliding) frequency */
    double phase;        /* 0 .. 1 */
} bk_phase_distortion;

bk_status bk_phase_distortion_init(bk_phase_distortion *o, float sample_rate);
/* Zero the phase and snap the current frequency to the target. */
void  bk_phase_distortion_reset(bk_phase_distortion *o);
void  bk_phase_distortion_set_param(bk_phase_distortion *o, int param, float value);
float bk_phase_distortion_get_param(const bk_phase_distortion *o, int param);
/* Set the frequency (glides if glide > 0). Velocity is ignored. */
void  bk_phase_distortion_note_on(bk_phase_distortion *o, float frequency, float velocity);
float bk_phase_distortion_tick(bk_phase_distortion *o);
void  bk_phase_distortion_process(bk_phase_distortion *o, float *out, int frames);

extern const bk_unit_class bk_phase_distortion_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PHASE_DISTORTION_H */
