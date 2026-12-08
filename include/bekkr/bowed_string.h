/*
 * bk_bowed_string — bowed-string physical model.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A string that keeps sounding while the bow moves: cello, violin and
 * fiddle-like sustained tones with a rosiny, slightly unstable edge.
 * Pressure sets how hard the bow grips (soft and airy to gritty);
 * position moves the contact point along the string, shifting which
 * harmonics are emphasised; damping darkens the string. Bend retunes
 * continuously and the bow re-excites the new pitch at once, so
 * vibrato and slides sound natural. Generator: no input, mono output;
 * silent until the first note.
 *
 * Topology: one delay loop of one period, closed by a one-pole damping
 * lowpass, a fixed 0.999 round-trip gain and a fractional-delay allpass
 * (tuning as in Jaffe–Smith). While the note is held, every sample a
 * friction force (bow velocity − string velocity) · pressure ·
 * exp(−5 |difference|) is added at the bow position: large differences
 * slip, small ones stick. This is a simplified excitation, not a full
 * bow-junction model; because the force is injected every sample, the
 * playing character shifts somewhat with sample rate. The string can
 * build up well past ±1 on long, low notes, so the output passes
 * through a transparent-below-threshold peak limiter (ceiling 0.99,
 * fast attack, ~150 ms release). The bow also leaves a DC offset of up
 * to about 0.5; high-pass downstream if that matters.
 *
 * Notes: note_on clears the string and starts bowing at the new pitch;
 * note_off lifts the bow and the string rings out. Velocity is ignored.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_bowed_string_memory_size() (16 KB at 44.1 kHz, enough for notes
 * down to about 11 Hz).
 *
 * References:
 *   D. A. Jaffe and J. O. Smith, "Extensions of the Karplus-Strong
 *   plucked-string algorithm", Computer Music Journal 7(2), 1983.
 *
 * Example:
 *   size_t size = bk_bowed_string_memory_size(48000.0f);
 *   bk_bowed_string s;
 *   bk_bowed_string_init(&s, 48000.0f, malloc(size), size);
 *   bk_bowed_string_note_on(&s, bk_note_to_hz(43), 1.0f);
 *   bk_bowed_string_process(&s, out, n);
 *   bk_bowed_string_note_off(&s);
 */
#ifndef BEKKR_BOWED_STRING_H
#define BEKKR_BOWED_STRING_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_bowed_string_param {
    BK_BOWED_STRING_PRESSURE = 0,  /* 0 .. 1, default 0.5: bow force */
    BK_BOWED_STRING_POSITION,      /* 0 .. 1, default 0.3: contact point */
    BK_BOWED_STRING_DAMPING,       /* 0 .. 1, default 0.3: high-frequency loss */
    BK_BOWED_STRING_BEND,          /* semitones, -12 .. 12, default 0 */
    BK_BOWED_STRING_NUM_PARAMS
} bk_bowed_string_param;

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

typedef struct bk_bowed_string {
    float  params[BK_BOWED_STRING_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double damp_coef, bend_mult;
    double lim_atk, lim_rel;
    /* state */
    bk_string_loop loop;
    double note_freq;      /* 0 = no note yet */
    int    pending;        /* restart the string on the next tick */
    int    active;         /* bow on the string */
    double lim_gain;       /* output limiter */
} bk_bowed_string;

size_t bk_bowed_string_memory_size(float sample_rate);
bk_status bk_bowed_string_init(bk_bowed_string *s, float sample_rate,
                               void *memory, size_t memory_size);
/* Silence the string and forget the note. */
void  bk_bowed_string_reset(bk_bowed_string *s);
void  bk_bowed_string_set_param(bk_bowed_string *s, int param, float value);
float bk_bowed_string_get_param(const bk_bowed_string *s, int param);
/* Start bowing at `frequency` Hz. Velocity is ignored. */
void  bk_bowed_string_note_on(bk_bowed_string *s, float frequency, float velocity);
/* Lift the bow; the string rings out. */
void  bk_bowed_string_note_off(bk_bowed_string *s);
float bk_bowed_string_tick(bk_bowed_string *s);
void  bk_bowed_string_process(bk_bowed_string *s, float *out, int frames);

extern const bk_unit_class bk_bowed_string_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_BOWED_STRING_H */
