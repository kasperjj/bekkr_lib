/*
 * bk_sample_hold — sample & hold for control signals.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Grabs a value at every clock tick and holds it until the next: the
 * classic stepped random modulation (source = random), or a stepped,
 * rhythmic copy of an LFO or any other control input (source = input).
 * Glide eases each new value in instead of jumping, from crisp steps
 * to slow random journeys; at very low rates (down to one value every
 * few hours) it becomes a slowly wandering, generative control.
 *
 * Clock: the internal clock runs at `rate` Hz, or locks to the tempo
 * when `sync` picks a beat division (4 bars down to 1/16). With clock =
 * trigger input it samples on each rising edge of the second input
 * (crossing 0.5, re-armed below 0.25); with clock = notes only, note-on
 * alone samples. note_on always takes a sample; in free-running mode it
 * also restarts the clock so the next tick is a full period later.
 *
 * Transport sync: like bk_ducker, the unit keeps its own beat clock
 * from beat 0 at reset; call bk_sample_hold_sync() to follow a host
 * transport.
 *
 * Inputs: 0 = signal to sample (control, nominally -1 .. 1; any range
 * passes), 1 = trigger (control, used when clock = trigger input).
 * Output: the held value, -1 .. 1 (random values are uniform in
 * -1 .. 1).
 *
 * Example (random filter steps on every 1/8 note):
 *   bk_sample_hold sh;
 *   bk_sample_hold_init(&sh, sr);
 *   bk_sample_hold_set_param(&sh, BK_SAMPLE_HOLD_SOURCE, BK_SAMPLE_HOLD_RANDOM);
 *   bk_sample_hold_set_param(&sh, BK_SAMPLE_HOLD_SYNC, BK_SAMPLE_HOLD_SYNC_1_8);
 *   for each sample:
 *     float m = bk_sample_hold_tick(&sh, 0.0f, 0.0f);
 *     cutoff = bk_param_modulate(&bk_ladder_class.params[BK_LADDER_CUTOFF],
 *                                base_cutoff, 0.25f * m);
 */
#ifndef BEKKR_SAMPLE_HOLD_H
#define BEKKR_SAMPLE_HOLD_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_sample_hold_param {
    BK_SAMPLE_HOLD_RATE = 0,  /* Hz, 0.0001 .. 100, default 2 (when sync is off) */
    BK_SAMPLE_HOLD_SYNC,      /* enum bk_sample_hold_division, default off */
    BK_SAMPLE_HOLD_TEMPO,     /* BPM, 20 .. 300, default 120 */
    BK_SAMPLE_HOLD_CLOCK,     /* enum bk_sample_hold_clock, default internal */
    BK_SAMPLE_HOLD_SOURCE,    /* enum bk_sample_hold_source, default input */
    BK_SAMPLE_HOLD_GLIDE,     /* 0 .. 1, default 0: fraction of the clock period */
    BK_SAMPLE_HOLD_NUM_PARAMS
} bk_sample_hold_param;

/* Tempo-locked clock period. "." = dotted, "T" = triplet. */
typedef enum bk_sample_hold_division {
    BK_SAMPLE_HOLD_SYNC_OFF = 0,
    BK_SAMPLE_HOLD_SYNC_4_BARS,
    BK_SAMPLE_HOLD_SYNC_2_BARS,
    BK_SAMPLE_HOLD_SYNC_1_1,
    BK_SAMPLE_HOLD_SYNC_1_2_DOTTED,
    BK_SAMPLE_HOLD_SYNC_1_2,
    BK_SAMPLE_HOLD_SYNC_1_4_DOTTED,
    BK_SAMPLE_HOLD_SYNC_1_4_TRIPLET,
    BK_SAMPLE_HOLD_SYNC_1_4,
    BK_SAMPLE_HOLD_SYNC_1_8_DOTTED,
    BK_SAMPLE_HOLD_SYNC_1_8_TRIPLET,
    BK_SAMPLE_HOLD_SYNC_1_8,
    BK_SAMPLE_HOLD_SYNC_1_16
} bk_sample_hold_division;

typedef enum bk_sample_hold_clock {
    BK_SAMPLE_HOLD_CLOCK_INTERNAL = 0,  /* rate / sync */
    BK_SAMPLE_HOLD_CLOCK_TRIGGER,       /* rising edges on input 1 */
    BK_SAMPLE_HOLD_CLOCK_NOTES          /* note_on only */
} bk_sample_hold_clock;

typedef enum bk_sample_hold_source {
    BK_SAMPLE_HOLD_INPUT = 0,  /* sample input 0 */
    BK_SAMPLE_HOLD_RANDOM      /* a fresh uniform random value, -1 .. 1 */
} bk_sample_hold_source;

typedef struct bk_sample_hold {
    float  params[BK_SAMPLE_HOLD_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double phase_inc;     /* free-running cycles per sample */
    double cycle_beats;   /* synced period in beats, 0 = free */
    double beat_inc;      /* beats per sample */
    double glide_coef;    /* 1 = jump */
    int    clock, random;
    /* state */
    double phase;
    double beat;
    double last_cycle;
    double held, out;
    int    armed, pending;
    uint32_t seed, rng;
} bk_sample_hold;

bk_status bk_sample_hold_init(bk_sample_hold *s, float sample_rate);
/* Clock and beat to 0, output to 0, random sequence restarts. The next
 * tick takes a sample. */
void  bk_sample_hold_reset(bk_sample_hold *s);
void  bk_sample_hold_set_param(bk_sample_hold *s, int param, float value);
float bk_sample_hold_get_param(const bk_sample_hold *s, int param);
/* Seed the random source (0 = default); restarts the sequence. */
void  bk_sample_hold_seed(bk_sample_hold *s, uint32_t seed);
/* Jump the beat clock to `beat` (quarter notes since song start). */
void  bk_sample_hold_sync(bk_sample_hold *s, double beat);
/* Take a sample on the next tick (what note_on does). */
void  bk_sample_hold_trigger(bk_sample_hold *s);
/* `in` is the signal, `trig` the trigger input (ignored unless clock =
 * trigger input). Returns the held (gliding) value. */
float bk_sample_hold_tick(bk_sample_hold *s, float in, float trig);
/* `trig` may be NULL. */
void  bk_sample_hold_process(bk_sample_hold *s, const float *in, const float *trig,
                             float *out, int frames);

extern const bk_unit_class bk_sample_hold_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SAMPLE_HOLD_H */
