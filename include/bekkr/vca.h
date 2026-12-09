/*
 * bk_vca — voltage-controlled-amplifier style gain stage.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The volume control you modulate. Drive `gain` from an envelope and a
 * continuous oscillator becomes notes; drive it from an LFO for tremolo.
 * It behaves like an analog VCA: the response is exponential-ish (gain
 * squared) so fades feel natural, it opens fast and closes a little
 * slower, a whisper of bleed (-60 dB) stays open at zero gain, and the
 * drive control adds tanh warmth when pushed. Mono in, mono out.
 *
 * Topology: target = gain²; an asymmetric one-pole slews toward it
 * (0.5 ms opening, 5 ms closing); out = in · (g + 0.001 · (1 − g)),
 * then, with drive above 0 dB, tanh(out · drive) / drive.
 *
 * Set BK_VCA_GAIN every sample (or every few) for audio-rate
 * modulation; the built-in slew smooths block-rate updates.
 *
 * Example:
 *   bk_vca v;
 *   bk_vca_init(&v, 48000.0f);
 *   for (int i = 0; i < n; i++) {
 *       bk_vca_set_param(&v, BK_VCA_GAIN, envelope[i]);
 *       buf[i] = bk_vca_tick(&v, buf[i]);
 *   }
 */
#ifndef BEKKR_VCA_H
#define BEKKR_VCA_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_vca_param {
    BK_VCA_GAIN = 0,  /* 0 .. 1, default 1 (applied squared) */
    BK_VCA_DRIVE,     /* dB, 0 .. 13.98 (×1 .. ×5), default 0 */
    BK_VCA_NUM_PARAMS
} bk_vca_param;

typedef struct bk_vca {
    float  params[BK_VCA_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double target;
    double drive;
    double open_coef, close_coef;
    /* runtime state */
    double current;
} bk_vca;

bk_status bk_vca_init(bk_vca *v, float sample_rate);
void  bk_vca_reset(bk_vca *v);
void  bk_vca_set_param(bk_vca *v, int param, float value);
float bk_vca_get_param(const bk_vca *v, int param);
float bk_vca_tick(bk_vca *v, float in);
void  bk_vca_process(bk_vca *v, const float *in, float *out, int frames);

extern const bk_unit_class bk_vca_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_VCA_H */
