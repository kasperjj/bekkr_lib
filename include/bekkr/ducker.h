/*
 * bk_ducker — tempo-locked volume ducker ("sidechain pumping").
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The classic pumping effect without a sidechain: at the start of every
 * beat division the volume dips and then recovers, locked to the tempo.
 * Put it on pads, bass or a whole bus to make room for an imagined (or
 * real) four-on-the-floor kick. Shape picks the recovery curve: pluck
 * (exponential, snappy), linear (a steady ramp) or smooth (a rounded
 * bell); amount sets how deep the dip goes. Mono in, mono out.
 *
 * Topology: an internal beat position advances at `tempo`; the phase
 * within the current division drives a fixed envelope (1 at the start
 * of the cycle, falling to 0), and gain = 1 − amount · envelope.
 *
 * Transport sync: the unit keeps its own beat clock, starting at beat 0
 * on init/reset. Hosts with a transport can call bk_ducker_sync() (as
 * often as every block) to lock the dips to their bar grid.
 *
 * Example:
 *   bk_ducker d;
 *   bk_ducker_init(&d, 48000.0f);
 *   bk_ducker_set_param(&d, BK_DUCKER_TEMPO, 128.0f);
 *   bk_ducker_set_param(&d, BK_DUCKER_DIVISION, BK_DUCKER_DIV_1_4);
 *   bk_ducker_sync(&d, host_beat);           // optional
 *   bk_ducker_process(&d, buf, buf, n);
 */
#ifndef BEKKR_DUCKER_H
#define BEKKR_DUCKER_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_ducker_param {
    BK_DUCKER_DIVISION = 0,  /* enum bk_ducker_division, default 1/4 */
    BK_DUCKER_SHAPE,         /* enum bk_ducker_shape, default pluck */
    BK_DUCKER_AMOUNT,        /* 0 .. 1, default 0.8: depth of the dip */
    BK_DUCKER_TEMPO,         /* BPM, 20 .. 300, default 120 */
    BK_DUCKER_NUM_PARAMS
} bk_ducker_param;

/* Length of one duck cycle. "." = dotted, "T" = triplet. */
typedef enum bk_ducker_division {
    BK_DUCKER_DIV_1_1 = 0,
    BK_DUCKER_DIV_1_2_DOTTED,
    BK_DUCKER_DIV_1_2,
    BK_DUCKER_DIV_1_4_DOTTED,
    BK_DUCKER_DIV_1_4_TRIPLET,
    BK_DUCKER_DIV_1_4,
    BK_DUCKER_DIV_1_8_DOTTED,
    BK_DUCKER_DIV_1_8_TRIPLET,
    BK_DUCKER_DIV_1_8,
    BK_DUCKER_DIV_1_16
} bk_ducker_division;

typedef enum bk_ducker_shape {
    BK_DUCKER_SHAPE_PLUCK = 0,  /* exponential recovery */
    BK_DUCKER_SHAPE_LINEAR,     /* straight ramp back up */
    BK_DUCKER_SHAPE_SMOOTH      /* cos² bell */
} bk_ducker_shape;

typedef struct bk_ducker {
    float  params[BK_DUCKER_NUM_PARAMS];
    double sample_rate;
    /* derived from params */
    double cycle_beats;
    double beat_inc;   /* beats per sample */
    int    shape;
    /* runtime state */
    double beat;
    bk_gr_meter gr_meter;      /* gain reduction, see the class meter hook */
} bk_ducker;

bk_status bk_ducker_init(bk_ducker *d, float sample_rate);
void  bk_ducker_reset(bk_ducker *d);
void  bk_ducker_set_param(bk_ducker *d, int param, float value);
float bk_ducker_get_param(const bk_ducker *d, int param);
/* Jump the internal beat clock to `beat` (quarter notes since the
 * host's song start, fractional). The next sample uses this position. */
void  bk_ducker_sync(bk_ducker *d, double beat);
float bk_ducker_tick(bk_ducker *d, float in);
void  bk_ducker_process(bk_ducker *d, const float *in, float *out, int frames);

extern const bk_unit_class bk_ducker_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_DUCKER_H */
