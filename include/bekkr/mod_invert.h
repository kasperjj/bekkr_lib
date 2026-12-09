/*
 * bk_mod_invert — flips a control signal upside down.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * High becomes low and low becomes high, so two params can move in
 * opposition from one source: an LFO opening one filter while closing
 * another, an envelope follower making a pad duck while the drums swell.
 * Bipolar mode mirrors around 0 (-x), for LFOs and other -1 .. 1
 * sources; unipolar mode mirrors around 0.5 (1 - x), for envelopes and
 * other 0 .. 1 sources, so an envelope at rest gives 1 and dips on each
 * note. `amount` blends from the untouched input (0) to fully flipped
 * (1); 0.5 in bipolar mode cancels the signal out.
 *
 * Control in, control out; the output is clipped to -1 .. 1.
 *
 * Example (two filters breathing in opposition):
 *   bk_mod_invert inv;
 *   bk_mod_invert_init(&inv, sr);
 *   for each sample:
 *     float l = lfo_value;                      // -1 .. 1
 *     float r = bk_mod_invert_tick(&inv, l);
 *     cutoff_a = bk_param_modulate(info, base, 0.3f * l);
 *     cutoff_b = bk_param_modulate(info, base, 0.3f * r);
 */
#ifndef BEKKR_MOD_INVERT_H
#define BEKKR_MOD_INVERT_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_mod_invert_param {
    BK_MOD_INVERT_MODE = 0,  /* enum bk_mod_invert_mode, default bipolar */
    BK_MOD_INVERT_AMOUNT,    /* 0 .. 1, default 1 */
    BK_MOD_INVERT_NUM_PARAMS
} bk_mod_invert_param;

typedef enum bk_mod_invert_mode {
    BK_MOD_INVERT_BIPOLAR = 0,  /* -x: mirror around 0 */
    BK_MOD_INVERT_UNIPOLAR      /* 1 - x: mirror around 0.5 */
} bk_mod_invert_mode;

typedef struct bk_mod_invert {
    float  params[BK_MOD_INVERT_NUM_PARAMS];
    double sample_rate;
    /* derived: out = scale·x + offset */
    double scale, offset;
} bk_mod_invert;

bk_status bk_mod_invert_init(bk_mod_invert *m, float sample_rate);
/* Stateless; provided for symmetry. */
void  bk_mod_invert_reset(bk_mod_invert *m);
void  bk_mod_invert_set_param(bk_mod_invert *m, int param, float value);
float bk_mod_invert_get_param(const bk_mod_invert *m, int param);
float bk_mod_invert_tick(bk_mod_invert *m, float in);
void  bk_mod_invert_process(bk_mod_invert *m, const float *in, float *out, int frames);

extern const bk_unit_class bk_mod_invert_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MOD_INVERT_H */
