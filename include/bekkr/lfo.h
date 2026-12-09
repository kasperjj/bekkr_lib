/*
 * bk_lfo — low-frequency oscillator: the workhorse modulation source.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A smooth or hard-edged periodic wave for filter sweeps, tremolo,
 * vibrato, auto-pan and slow timbral drift. Shapes: sine, triangle, saw
 * up, saw down and square; `width` skews the triangle (toward a saw or
 * a ramp) and sets the square's pulse width. `smooth` rounds hard edges
 * so a square or saw into a VCA does not click.
 *
 * Rate: free-running in Hz (0.01 .. 100, log), or `slow` mode where the
 * same knob counts cycles per minute (one cycle every 100 minutes up to
 * 100 per minute) for drifts across a whole song section. Or tempo-sync
 * it: `sync` picks a cycle length from 16 bars down to 1/32 at `tempo`.
 *
 * Phase behaviour: the phase is always integrated, so modulating the
 * rate (or tempo, or switching division) bends the wave smoothly — FM,
 * never a jump. When synced, the phase is additionally locked to the
 * beat grid: LFOs at the same division move together, and after a
 * division change the LFO glides back onto the grid within about one
 * cycle. bk_lfo_sync() locks the grid to a host transport. `phase`
 * offsets the wave (0.25 = a quarter cycle ahead). With `retrigger`,
 * note_on restarts the cycle (and, when synced, the grid) from `phase`.
 *
 * Outputs (both bipolar -1 .. 1): out, and quadrature — the same wave a
 * quarter cycle later, for circular panning or two-axis motion.
 * bk_lfo_tick() writes both; pass NULL for `quadrature` if unused.
 *
 * Example — slow filter sweep on a ladder filter:
 *   bk_lfo l;
 *   bk_lfo_init(&l, 48000.0f);
 *   bk_lfo_set_param(&l, BK_LFO_RATE, 0.2f);
 *   const bk_param_info *cut = &bk_ladder_class.params[BK_LADDER_CUTOFF];
 *   for (int i = 0; i < n; i++) {
 *       float m = bk_lfo_tick(&l, NULL);
 *       bk_ladder_set_param(&f, BK_LADDER_CUTOFF,
 *                           bk_param_modulate(cut, 800.0f, 0.3f * m));
 *       out[i] = bk_ladder_tick(&f, in[i]);
 *   }
 */
#ifndef BEKKR_LFO_H
#define BEKKR_LFO_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_lfo_param {
    BK_LFO_SHAPE = 0,   /* enum bk_lfo_shape, default sine */
    BK_LFO_RATE,        /* Hz (per minute when slow), 0.01 .. 100, default 1 */
    BK_LFO_SLOW,        /* bool, default 0: rate counts cycles per minute */
    BK_LFO_SYNC,        /* 0 = off, 1.. = division (see bk_lfo_sync_beats), default 0 */
    BK_LFO_TEMPO,       /* BPM, 20 .. 300, default 120 */
    BK_LFO_PHASE,       /* cycles, 0 .. 1, default 0 */
    BK_LFO_WIDTH,       /* 0 .. 1, default 0.5: triangle skew / pulse width */
    BK_LFO_SMOOTH,      /* 0 .. 1, default 0: edge rounding */
    BK_LFO_RETRIGGER,   /* bool, default 0: note_on restarts the cycle */
    BK_LFO_NUM_PARAMS
} bk_lfo_param;

typedef enum bk_lfo_shape {
    BK_LFO_SINE = 0,
    BK_LFO_TRIANGLE,
    BK_LFO_SAW_UP,
    BK_LFO_SAW_DOWN,
    BK_LFO_SQUARE
} bk_lfo_shape;

/* Cycle length in beats for a `sync` value; 0 when off. Choices:
 * off, 16 bars, 8 bars, 4 bars, 2 bars, 1/1, 1/2., 1/2, 1/4., 1/4T,
 * 1/4, 1/8., 1/8T, 1/8, 1/16T, 1/16, 1/32. */
double bk_lfo_sync_beats(int sync);

typedef struct bk_lfo {
    float  params[BK_LFO_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double inc;          /* cycles per sample */
    double beat_inc;     /* beats per sample */
    double cycle_beats;  /* > 0 when synced */
    double smooth_coef;  /* 1 = no smoothing */
    /* state */
    double beat;         /* beat clock */
    double phase;        /* integrated cycle phase, 0 .. 1 */
    double z[2];         /* smoothing state: out, quadrature */
} bk_lfo;

bk_status bk_lfo_init(bk_lfo *l, float sample_rate);
void  bk_lfo_reset(bk_lfo *l);
void  bk_lfo_set_param(bk_lfo *l, int param, float value);
float bk_lfo_get_param(const bk_lfo *l, int param);
/* Jump the beat clock to `beat` (quarter notes since the host's song
 * start). When synced, the phase snaps onto the grid. */
void  bk_lfo_sync(bk_lfo *l, double beat);
/* Restart the cycle at `phase` (as note_on does with retrigger on). */
void  bk_lfo_retrigger(bk_lfo *l);
/* One sample. Returns `out`; writes the quadrature output if non-NULL. */
float bk_lfo_tick(bk_lfo *l, float *quadrature);
/* Block. `quadrature` may be NULL. */
void  bk_lfo_process(bk_lfo *l, float *out, float *quadrature, int frames);

extern const bk_unit_class bk_lfo_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_LFO_H */
