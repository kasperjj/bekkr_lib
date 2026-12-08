/*
 * bk_blown_pipe — wind-instrument physical model.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A breath-driven tube: flute, recorder, clarinet and brassy tones,
 * with breath noise in the sound and a voice that sputters or overblows
 * when pushed. Breath sets the blowing pressure; embouchure sets how
 * sharply the reed or jet responds (soft is flute-like, hard is
 * clarinet- or brass-like); damping darkens the tube. Sustains while
 * the note is held. Generator: no input, mono output; silent until the
 * first note.
 *
 * Topology: one delay loop of one period (the tube), closed by a
 * one-pole damping lowpass, a fixed 0.999 round-trip gain and a
 * fractional-delay allpass (tuning as in Jaffe–Smith). While the note
 * is held, a jet term 0.4 · tanh(sharpness · (0.7 · breath · noise +
 * 0.6 · tube)) is added to what is written back: turbulent breath plus
 * feedback from the tube, so the jet locks to the tube's resonance. A
 * 1 Hz DC blocker in the loop keeps the tube from latching onto a DC
 * offset. The output is the tube signal scaled by 0.1, through a peak
 * limiter (ceiling 0.99, fast attack, ~150 ms release): the jet keeps
 * pumping energy in, so held notes grow loud, and the limiter rides
 * them down. Breath noise is drawn from a per-instance generator,
 * re-seeded on reset.
 *
 * Notes: note_on clears the tube and starts blowing at the new pitch
 * (fixed until the next note); note_off stops the breath and the tube
 * rings out. Velocity is ignored.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_blown_pipe_memory_size() (16 KB at 44.1 kHz, enough for notes down
 * to about 11 Hz).
 *
 * References:
 *   D. A. Jaffe and J. O. Smith, "Extensions of the Karplus-Strong
 *   plucked-string algorithm", Computer Music Journal 7(2), 1983.
 *
 * Example:
 *   size_t size = bk_blown_pipe_memory_size(48000.0f);
 *   bk_blown_pipe p;
 *   bk_blown_pipe_init(&p, 48000.0f, malloc(size), size);
 *   bk_blown_pipe_note_on(&p, bk_note_to_hz(67), 1.0f);
 *   bk_blown_pipe_process(&p, out, n);
 *   bk_blown_pipe_note_off(&p);
 */
#ifndef BEKKR_BLOWN_PIPE_H
#define BEKKR_BLOWN_PIPE_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_blown_pipe_param {
    BK_BLOWN_PIPE_BREATH = 0,   /* 0 .. 1, default 0.6: blowing pressure */
    BK_BLOWN_PIPE_EMBOUCHURE,   /* 0 .. 1, default 0.4: reed/jet sharpness */
    BK_BLOWN_PIPE_DAMPING,      /* 0 .. 1, default 0.3: high-frequency loss */
    BK_BLOWN_PIPE_NUM_PARAMS
} bk_blown_pipe_param;

/* The delay loop shared by the string and pipe models. Private. */
#ifndef BK_STRING_LOOP_DEFINED
#define BK_STRING_LOOP_DEFINED
typedef struct bk_string_loop {
    float *buf;
    int    cap;      /* buffer length */
    int    pos;      /* read/write head */
    int    period;   /* integer loop length; 0 = silent */
    double frac;     /* fractional part realised by the allpass, 0 .. 1.5 */
    double lp;       /* damping lowpass state */
    double ap_x, ap_y;
} bk_string_loop;
#endif

typedef struct bk_blown_pipe {
    float  params[BK_BLOWN_PIPE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double damp_coef, sharpness;
    double dc_coef, lim_atk, lim_rel;
    /* state */
    bk_string_loop loop;
    uint32_t rng;
    double note_freq;      /* 0 = no note yet */
    int    pending;        /* restart the tube on the next tick */
    int    active;         /* breath on */
    double dc_x, dc_y;     /* in-loop DC blocker */
    double lim_gain;       /* output limiter */
} bk_blown_pipe;

size_t bk_blown_pipe_memory_size(float sample_rate);
bk_status bk_blown_pipe_init(bk_blown_pipe *p, float sample_rate,
                             void *memory, size_t memory_size);
/* Silence the tube, forget the note and re-seed the breath noise. */
void  bk_blown_pipe_reset(bk_blown_pipe *p);
void  bk_blown_pipe_set_param(bk_blown_pipe *p, int param, float value);
float bk_blown_pipe_get_param(const bk_blown_pipe *p, int param);
/* Start blowing at `frequency` Hz. Velocity is ignored. */
void  bk_blown_pipe_note_on(bk_blown_pipe *p, float frequency, float velocity);
/* Stop the breath; the tube rings out. */
void  bk_blown_pipe_note_off(bk_blown_pipe *p);
float bk_blown_pipe_tick(bk_blown_pipe *p);
void  bk_blown_pipe_process(bk_blown_pipe *p, float *out, int frames);

extern const bk_unit_class bk_blown_pipe_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_BLOWN_PIPE_H */
