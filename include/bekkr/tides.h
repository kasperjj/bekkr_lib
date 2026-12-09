/*
 * bk_tides — four-output wave LFO: buoys bobbing on a rolling swell.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A wave rolls past four buoys spaced along it; each output is one
 * buoy's height. They trace the same shape in a staggered chase — route
 * them to four params (four filter bands, pan positions, voices' levels)
 * and motion travels across the patch like a wave across water.
 *
 * The wave is a sine whose phase is warped by `break`: 0 is a rounded,
 * rolling swell; toward 1 the crest leans forward with a steep front
 * like a wave about to break, so each buoy surges up as the face
 * arrives and ebbs slowly behind it. `variance` lets a second,
 * eight times slower sine swell the wave height between (1 − variance)
 * and 1, like sets of bigger and smaller waves. `spread` sets the buoy
 * spacing: 1 puts them a quarter wavelength apart (a full cycle across
 * the four), 0 stacks them so all four move together.
 *
 * Rate and sync work like bk_lfo: free-running in Hz, or tempo-synced
 * from 16 bars to 1/32 with the carrier (and its slower swell) locked
 * to the beat grid; rate and division changes bend smoothly, never
 * jump. bk_tides_sync() follows a host transport.
 *
 * Outputs (all bipolar -1 .. 1): buoy_1 .. buoy_4. bk_tides_tick()
 * writes all four.
 *
 * Example — a wave of brightness across four filter bands:
 *   bk_tides t;
 *   bk_tides_init(&t, 48000.0f);
 *   float o[BK_TIDES_NUM_OUTPUTS];
 *   bk_tides_tick(&t, o);
 *   for (int b = 0; b < 4; b++)
 *       gain[b] = bk_param_modulate(info, 0.5f, 0.4f * o[b]);
 */
#ifndef BEKKR_TIDES_H
#define BEKKR_TIDES_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_TIDES_NUM_OUTPUTS 4

typedef enum bk_tides_param {
    BK_TIDES_RATE = 0,   /* Hz, 0.01 .. 10, default 0.25 */
    BK_TIDES_SYNC,       /* 0 = off, 1.. = division as bk_lfo, default 0 */
    BK_TIDES_TEMPO,      /* BPM, 20 .. 300, default 120 */
    BK_TIDES_VARIANCE,   /* 0 .. 1, default 0.3 */
    BK_TIDES_BREAK,      /* 0 .. 1, default 0 */
    BK_TIDES_SPREAD,     /* 0 .. 1, default 1 */
    BK_TIDES_NUM_PARAMS
} bk_tides_param;

typedef struct bk_tides {
    float  params[BK_TIDES_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double inc, beat_inc, cycle_beats;
    /* state: carrier and swell clocks (beat, phase) */
    double beat, phase;
    double swell_beat, swell_phase;
} bk_tides;

bk_status bk_tides_init(bk_tides *t, float sample_rate);
void  bk_tides_reset(bk_tides *t);
void  bk_tides_set_param(bk_tides *t, int param, float value);
float bk_tides_get_param(const bk_tides *t, int param);
/* Jump the beat clock to `beat` (quarter notes). When synced, the
 * carrier and swell snap onto the grid. */
void  bk_tides_sync(bk_tides *t, double beat);
/* One sample: writes the four buoys to out[0..3]. */
void  bk_tides_tick(bk_tides *t, float out[BK_TIDES_NUM_OUTPUTS]);
/* Block: out[0..3] are the four output buffers (any may be NULL). */
void  bk_tides_process(bk_tides *t, float *const out[BK_TIDES_NUM_OUTPUTS], int frames);

extern const bk_unit_class bk_tides_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_TIDES_H */
