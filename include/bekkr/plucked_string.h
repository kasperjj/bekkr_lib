/*
 * bk_plucked_string — plucked-string physical model.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Each note plucks a virtual string: a burst of noise rings out as a
 * pitched, naturally decaying tone, bright at first and mellowing as it
 * fades, like a guitar, harp or koto. Decay sets the sustain, damping
 * the brightness, hardness the pluck (low = soft, mallet-like thump;
 * high = bright pick). Every note re-plucks the same string
 * (monophonic). Generator: no input, mono output; silent until the
 * first note.
 *
 * Topology: Karplus–Strong. A delay line one period long is filled with
 * one-pole-smoothed noise (amplitude = excitation × velocity) and fed
 * back through a one-pole damping lowpass, a loop gain (0.95 .. 0.999
 * per round trip) and a first-order allpass that tunes the fractional
 * part of the period (Jaffe–Smith), so pitch stays accurate high up.
 * The pitch is fixed at note_on. There is no note_off: the string rings
 * until it decays or is plucked again.
 *
 * The pluck noise comes from a per-instance generator that restarts
 * from its seed on every reset (bk_plucked_string_seed), so renders are
 * repeatable and differently seeded voices pluck differently.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_plucked_string_memory_size() (16 KB at 44.1 kHz, enough for notes
 * down to about 11 Hz).
 *
 * References:
 *   K. Karplus and A. Strong, "Digital synthesis of plucked-string and
 *   drum timbres", Computer Music Journal 7(2), 1983.
 *   D. A. Jaffe and J. O. Smith, "Extensions of the Karplus-Strong
 *   plucked-string algorithm", Computer Music Journal 7(2), 1983.
 *
 * Example:
 *   size_t size = bk_plucked_string_memory_size(48000.0f);
 *   bk_plucked_string s;
 *   bk_plucked_string_init(&s, 48000.0f, malloc(size), size);
 *   bk_plucked_string_note_on(&s, bk_note_to_hz(52), 0.9f);
 *   bk_plucked_string_process(&s, out, n);
 */
#ifndef BEKKR_PLUCKED_STRING_H
#define BEKKR_PLUCKED_STRING_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_plucked_string_param {
    BK_PLUCKED_STRING_DECAY = 0,   /* 0 .. 1, default 0.7: sustain */
    BK_PLUCKED_STRING_DAMPING,     /* 0 .. 1, default 0.3: high-frequency loss */
    BK_PLUCKED_STRING_EXCITATION,  /* 0 .. 1, default 0.8: pluck strength */
    BK_PLUCKED_STRING_HARDNESS,    /* 0 .. 1, default 1: pluck brightness */
    BK_PLUCKED_STRING_NUM_PARAMS
} bk_plucked_string_param;

/* The Karplus–Strong delay loop. Private. */
typedef struct bk_string_loop {
    float *buf;
    int    cap;      /* buffer length */
    int    pos;      /* read/write head */
    int    period;   /* integer loop length; 0 = silent */
    double frac;     /* fractional part realised by the allpass, 0 .. 1.5 */
    double lp;       /* damping lowpass state */
    double ap_x, ap_y;
} bk_string_loop;

typedef struct bk_plucked_string {
    float  params[BK_PLUCKED_STRING_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double loop_gain, damp_coef, smooth_coef;
    /* state */
    bk_string_loop loop;
    uint32_t seed, rng;
    double note_freq;      /* 0 = no note yet */
    double velocity;
    int    pending;        /* pluck on the next tick */
    int    quiet;          /* consecutive near-silent samples (idle detection) */
} bk_plucked_string;

size_t bk_plucked_string_memory_size(float sample_rate);
bk_status bk_plucked_string_init(bk_plucked_string *s, float sample_rate,
                                 void *memory, size_t memory_size);
/* Silence the string and restart the pluck noise from the seed. */
void  bk_plucked_string_reset(bk_plucked_string *s);
/* Seed the pluck noise (0 = default). The sequence restarts from it now
 * and on every reset, so renders are repeatable; different seeds give
 * each voice of a polyphonic patch its own pluck. */
void  bk_plucked_string_seed(bk_plucked_string *s, uint32_t seed);
void  bk_plucked_string_set_param(bk_plucked_string *s, int param, float value);
float bk_plucked_string_get_param(const bk_plucked_string *s, int param);
/* Pluck at `frequency` Hz; `velocity` 0 .. 1 scales the pluck. The
 * excitation is built on the next tick, from the params at that time. */
void  bk_plucked_string_note_on(bk_plucked_string *s, float frequency, float velocity);
float bk_plucked_string_tick(bk_plucked_string *s);
void  bk_plucked_string_process(bk_plucked_string *s, float *out, int frames);
/* Nonzero while the string is still ringing (until the loop has stayed
 * below -100 dB for a full period). */
int   bk_plucked_string_active(const bk_plucked_string *s);

extern const bk_unit_class bk_plucked_string_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PLUCKED_STRING_H */
