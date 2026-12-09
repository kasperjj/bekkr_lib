/*
 * bk_svf — clean multimode state-variable filter.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The workhorse filter: clean, accurate lowpass, highpass, bandpass or
 * notch, with resonance up to a singing peak. The default tone-shaping
 * move: sweep the cutoff with an envelope or LFO for motion, raise the
 * resonance to make the sweep vocal, add a little drive to warm up what
 * is left after the cut. Precise across the whole range; reach for the
 * ladder filter when you want dirt and attitude instead. Mono in, mono
 * out.
 *
 * Topology: optional tanh input drive (level-compensated) into a
 * zero-delay-feedback trapezoidal state-variable filter; the mode picks
 * which of its outputs you hear.
 *
 * References:
 *   V. Zavalishin, "The Art of VA Filter Design", 2012.
 *
 * Example:
 *   bk_svf f;
 *   bk_svf_init(&f, 48000.0f);
 *   bk_svf_set_param(&f, BK_SVF_MODE, BK_SVF_BANDPASS);
 *   bk_svf_set_param(&f, BK_SVF_CUTOFF, 1200.0f);
 *   bk_svf_set_param(&f, BK_SVF_RESONANCE, 0.4f);
 *   bk_svf_process(&f, buf, buf, n);    // in place
 */
#ifndef BEKKR_SVF_H
#define BEKKR_SVF_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_svf_param {
    BK_SVF_MODE = 0,     /* enum bk_svf_mode, default lowpass */
    BK_SVF_CUTOFF,       /* Hz, 20 .. 20000, default 1551.65 */
    BK_SVF_RESONANCE,    /* 0 .. 1 (Q 0.5 .. 20), default 0 */
    BK_SVF_DRIVE,        /* dB, 0 .. 20, default 0 */
    BK_SVF_NUM_PARAMS
} bk_svf_param;

typedef enum bk_svf_mode {
    BK_SVF_LOWPASS = 0,
    BK_SVF_HIGHPASS,
    BK_SVF_BANDPASS,
    BK_SVF_NOTCH
} bk_svf_mode;

typedef struct bk_svf {
    float  params[BK_SVF_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double coef[4];   /* k, a1, a2, a3 */
    double drive;     /* linear, >= 1 */
    int    mode;
    /* state */
    double ic[2];
} bk_svf;

bk_status bk_svf_init(bk_svf *f, float sample_rate);
void  bk_svf_reset(bk_svf *f);
void  bk_svf_set_param(bk_svf *f, int param, float value);
float bk_svf_get_param(const bk_svf *f, int param);
float bk_svf_tick(bk_svf *f, float in);
void  bk_svf_process(bk_svf *f, const float *in, float *out, int frames);

extern const bk_unit_class bk_svf_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SVF_H */
