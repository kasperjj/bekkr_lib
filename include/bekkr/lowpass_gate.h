/*
 * bk_lowpass_gate — optical-style low-pass gate, struck by notes.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Volume and brightness in one organ, with the lazy natural decay of an
 * optical (LED + photocell) gate: notes don't just get quieter as they
 * fade, they get darker, the way struck things do. Strike it with bk_lowpass_gate_trigger() (or
 * the class note_on) and it opens and dies away by itself, no envelope
 * needed: the classic way to turn a continuous oscillator into bongo-like
 * plucked notes. Offset sets how open it rests between hits, decay the
 * tail length, resonance a nasal edge, and mode picks filter only, gate
 * only, or both (the magic one). Mono in, mono out.
 *
 * Topology: a dual-rate photocell envelope (fast strike, slower tail)
 * sets a level; its square drives both a VCA gain and the cutoff of a
 * one-pole lowpass (200 Hz closed .. 18 kHz open) with a soft tanh
 * input. A very quiet bleed of the input leaks through in the gate
 * modes, as in an analog gate.
 *
 * Example:
 *   bk_lowpass_gate g;
 *   bk_lowpass_gate_init(&g, 48000.0f);
 *   bk_lowpass_gate_trigger(&g, 1.0f);      // on each note
 *   bk_lowpass_gate_process(&g, osc, out, n);
 */
#ifndef BEKKR_LOWPASS_GATE_H
#define BEKKR_LOWPASS_GATE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_lowpass_gate_param {
    BK_LOWPASS_GATE_MODE = 0,   /* enum bk_lowpass_gate_mode, default both */
    BK_LOWPASS_GATE_OFFSET,     /* 0 .. 1, default 0: resting openness */
    BK_LOWPASS_GATE_DECAY,      /* s, 0.005 .. 0.305, default 0.095 */
    BK_LOWPASS_GATE_RESONANCE,  /* 0 .. 1, default 0 */
    BK_LOWPASS_GATE_NUM_PARAMS
} bk_lowpass_gate_param;

typedef enum bk_lowpass_gate_mode {
    BK_LOWPASS_GATE_FILTER = 0,  /* lowpass only, no level change */
    BK_LOWPASS_GATE_GATE,        /* level only (VCA) */
    BK_LOWPASS_GATE_BOTH         /* lowpass and level together */
} bk_lowpass_gate_mode;

typedef struct bk_lowpass_gate {
    float  params[BK_LOWPASS_GATE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double fast_decay, slow_decay, attack;
    double q;
    /* state */
    double cell, strike, tail;
    double lp;
} bk_lowpass_gate;

bk_status bk_lowpass_gate_init(bk_lowpass_gate *g, float sample_rate);
void  bk_lowpass_gate_reset(bk_lowpass_gate *g);
void  bk_lowpass_gate_set_param(bk_lowpass_gate *g, int param, float value);
float bk_lowpass_gate_get_param(const bk_lowpass_gate *g, int param);
/* Strike the gate. velocity 0 .. 1 scales the strike (1 = full open). */
void  bk_lowpass_gate_trigger(bk_lowpass_gate *g, float velocity);
float bk_lowpass_gate_tick(bk_lowpass_gate *g, float in);
void  bk_lowpass_gate_process(bk_lowpass_gate *g, const float *in, float *out, int frames);
/* Nonzero while the photocell is still lit after a strike (its gain
 * above -80 dB). Once it is dark the gate rests at its offset level. */
int   bk_lowpass_gate_active(const bk_lowpass_gate *g);
/* Current gate openness 0 .. 1 (offset included), e.g. to drive other
 * modulation from the same strike. */
float bk_lowpass_gate_get_level(const bk_lowpass_gate *g);

extern const bk_unit_class bk_lowpass_gate_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_LOWPASS_GATE_H */
