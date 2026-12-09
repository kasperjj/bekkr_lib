/*
 * bk_rim — rim shot / cross-stick / wood block voice.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Two slightly detuned sines give a woody, beating tone; a short noise
 * burst on the front is the stick attack. Mostly click at a low tune is
 * a cross-stick, click and body together a classic rim shot, mostly body
 * at a high tune a wood block or cowbell-ish knock. Generator: no input,
 * mono output, peaks at about ±velocity.
 *
 * Topology: sines at `tune` and `tune` + 7 Hz (a constant beat rate
 * across the range), averaged and scaled by `body`, plus white noise
 * scaled by `click` and a fixed 5 ms click envelope; the sum goes
 * through an exponential amp envelope. Each trigger restarts both
 * phases. Once both envelopes fall below -80 dB the voice idles.
 *
 * The noise comes from a per-instance generator, so renders are
 * repeatable: bk_rim_reset() restarts it from the seed. Give layered
 * instances different seeds with bk_rim_seed().
 *
 * Triggering: bk_rim_trigger(). Through the generic class, note_on
 * fires the voice and ignores the note frequency; there is no note_off.
 *
 * Example:
 *   bk_rim r;
 *   bk_rim_init(&r, 48000.0f);
 *   bk_rim_set_param(&r, BK_RIM_TUNE, 1800.0f);   // wood block
 *   bk_rim_set_param(&r, BK_RIM_CLICK, 0.1f);
 *   bk_rim_trigger(&r, 1.0f);
 *   bk_rim_process(&r, out, n);
 */
#ifndef BEKKR_RIM_H
#define BEKKR_RIM_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_rim_param {
    BK_RIM_TUNE = 0,   /* Hz, 200 .. 3000, default 774.6 */
    BK_RIM_CLICK,      /* 0 .. 1, default 0.6 */
    BK_RIM_BODY,       /* 0 .. 1, default 0.5 */
    BK_RIM_DECAY,      /* s, 0.01 .. 0.3, default 0.0281 */
    BK_RIM_NUM_PARAMS
} bk_rim_param;

typedef struct bk_rim {
    float  params[BK_RIM_NUM_PARAMS];
    double sample_rate;
    uint32_t seed;
    /* derived */
    double dt_a, dt_b;
    double amp_coef, click_coef;
    /* state */
    double phase_a, phase_b;
    double amp_env, click_env;
    uint32_t rng;
} bk_rim;

bk_status bk_rim_init(bk_rim *r, float sample_rate);
/* Silence the voice and restart the noise sequence. */
void  bk_rim_reset(bk_rim *r);
void  bk_rim_set_param(bk_rim *r, int param, float value);
float bk_rim_get_param(const bk_rim *r, int param);
/* Seed the noise generator: the sequence restarts from `seed` now and
 * at every reset. 0 selects this voice's own default seed (each drum
 * has a different one, so layered voices don't share noise). */
void  bk_rim_seed(bk_rim *r, uint32_t seed);
/* Fire the voice. `velocity` 0 .. 1 sets the peak level. */
void  bk_rim_trigger(bk_rim *r, float velocity);
float bk_rim_tick(bk_rim *r);
void  bk_rim_process(bk_rim *r, float *out, int frames);
/* Nonzero while the hit is still sounding (either envelope above -80 dB). */
int   bk_rim_active(const bk_rim *r);

extern const bk_unit_class bk_rim_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_RIM_H */
