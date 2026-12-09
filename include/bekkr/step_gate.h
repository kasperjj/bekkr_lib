/*
 * bk_step_gate — tempo-locked 8-step rhythmic gate ("trance gate").
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Chops a sustained sound into a rhythm. Each of up to eight steps
 * opens or closes the signal, advancing at a tempo-synced division.
 * Fade sweeps from a hard, clicky chop to a soft tremolo-like swell.
 * Put it after pads, drones or chords to carve a moving pattern out of a
 * continuous tone, much like sidechain gating but driven by a pattern
 * rather than an envelope. Mono in, mono out.
 *
 * Topology: an internal beat position advances at `tempo`; the current
 * step (beat / division, modulo length) picks a target of 0 or 1, and
 * a one-pole with time constant `fade` glides the gain toward it.
 *
 * Transport sync: the unit keeps its own beat clock, starting at beat 0
 * (step 1) on init/reset. Hosts with a transport can call
 * bk_step_gate_sync() to lock the pattern to their bar grid.
 *
 * Example:
 *   bk_step_gate g;
 *   bk_step_gate_init(&g, 48000.0f);
 *   bk_step_gate_set_param(&g, BK_STEP_GATE_STEP2, 1.0f);
 *   bk_step_gate_set_param(&g, BK_STEP_GATE_DIVISION, BK_STEP_GATE_DIV_1_16);
 *   bk_step_gate_process(&g, buf, buf, n);
 */
#ifndef BEKKR_STEP_GATE_H
#define BEKKR_STEP_GATE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_step_gate_param {
    BK_STEP_GATE_STEP1 = 0,  /* bool, default 1 */
    BK_STEP_GATE_STEP2,      /* bool, default 0 */
    BK_STEP_GATE_STEP3,      /* bool, default 1 */
    BK_STEP_GATE_STEP4,      /* bool, default 0 */
    BK_STEP_GATE_STEP5,      /* bool, default 1 */
    BK_STEP_GATE_STEP6,      /* bool, default 0 */
    BK_STEP_GATE_STEP7,      /* bool, default 1 */
    BK_STEP_GATE_STEP8,      /* bool, default 0 */
    BK_STEP_GATE_LENGTH,     /* steps, 1 .. 8, default 8 */
    BK_STEP_GATE_DIVISION,   /* enum bk_step_gate_division, default 1/8 */
    BK_STEP_GATE_FADE,       /* s, 0.0005 .. 0.08, default 0.0005 */
    BK_STEP_GATE_TEMPO,      /* BPM, 20 .. 300, default 120 */
    BK_STEP_GATE_NUM_PARAMS
} bk_step_gate_param;

/* Length of one step. "." = dotted, "T" = triplet. */
typedef enum bk_step_gate_division {
    BK_STEP_GATE_DIV_1_1 = 0,
    BK_STEP_GATE_DIV_1_2_DOTTED,
    BK_STEP_GATE_DIV_1_2,
    BK_STEP_GATE_DIV_1_4_DOTTED,
    BK_STEP_GATE_DIV_1_4_TRIPLET,
    BK_STEP_GATE_DIV_1_4,
    BK_STEP_GATE_DIV_1_8_DOTTED,
    BK_STEP_GATE_DIV_1_8_TRIPLET,
    BK_STEP_GATE_DIV_1_8,
    BK_STEP_GATE_DIV_1_16
} bk_step_gate_division;

typedef struct bk_step_gate {
    float  params[BK_STEP_GATE_NUM_PARAMS];
    double sample_rate;
    /* derived from params */
    double step_beats;
    double beat_inc;   /* beats per sample */
    double coef;       /* fade one-pole */
    int    length;
    /* runtime state */
    double beat;
    double env;
} bk_step_gate;

bk_status bk_step_gate_init(bk_step_gate *g, float sample_rate);
void  bk_step_gate_reset(bk_step_gate *g);
void  bk_step_gate_set_param(bk_step_gate *g, int param, float value);
float bk_step_gate_get_param(const bk_step_gate *g, int param);
/* Jump the internal beat clock to `beat` (quarter notes since the
 * host's song start, fractional). The next sample uses this position. */
void  bk_step_gate_sync(bk_step_gate *g, double beat);
float bk_step_gate_tick(bk_step_gate *g, float in);
void  bk_step_gate_process(bk_step_gate *g, const float *in, float *out, int frames);

extern const bk_unit_class bk_step_gate_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_STEP_GATE_H */
