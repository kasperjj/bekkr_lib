/*
 * bk_macro — a knob as a control signal.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Outputs its `value` param as a control signal, 0 .. 1, smoothed over
 * a few milliseconds so turning it never clicks. Inside a patch it is
 * how one exposed knob becomes a modulation source: wire it through
 * modulations to as many params as it should move, each with its own
 * depth, and the knob plays them all (the macros of bekkr synths).
 *
 * Example:
 *   bk_macro m;
 *   bk_macro_init(&m, sr);
 *   bk_macro_set_param(&m, BK_MACRO_VALUE, 0.7f);
 *   float v = bk_macro_tick(&m);   // glides to 0.7 within ~5 ms
 */
#ifndef BEKKR_MACRO_H
#define BEKKR_MACRO_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_macro_param {
    BK_MACRO_VALUE = 0,   /* 0 .. 1, default 0: the output */
    BK_MACRO_NUM_PARAMS
} bk_macro_param;

typedef struct bk_macro {
    float  params[BK_MACRO_NUM_PARAMS];
    double coef;     /* one-pole smoothing */
    double value;    /* state */
} bk_macro;

bk_status bk_macro_init(bk_macro *m, float sample_rate);
/* Jumps the output to the param's value. */
void  bk_macro_reset(bk_macro *m);
void  bk_macro_set_param(bk_macro *m, int param, float value);
float bk_macro_get_param(const bk_macro *m, int param);
float bk_macro_tick(bk_macro *m);
void  bk_macro_process(bk_macro *m, float *out, int frames);

extern const bk_unit_class bk_macro_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MACRO_H */
