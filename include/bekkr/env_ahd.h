/*
 * bk_env_ahd — attack/hold/decay envelope (control source).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Rises on note-on, holds at the peak for as long as the note is held,
 * then falls on note-off. The sustained-note partner to bk_env_ad: use
 * it on a VCA or filter when note lengths matter and a pluck would cut
 * them short. Attack softens the start, decay is the release tail, and
 * each stage has its own curve from snappy (negative) through linear (0)
 * to a soft swell (positive).
 *
 * A note-off that arrives during the attack lets the attack finish
 * before the decay starts, so even very short notes reach the peak.
 * (bk_env_adsr releases at once instead and adds a sustain level.)
 *
 * Output: one control signal, 0 .. 1 (unipolar). Velocity scales the
 * peak by the `velocity` amount. The gate stays open while any note is
 * held; trigger modes as in bk_env_ad (retrigger from the current
 * level, reset to zero, legato).
 *
 * Through the generic class, note_on/note_off are the gate; there is no
 * input; `active` reports whether the envelope is still moving or held.
 *
 * Example (gate a drone):
 *   bk_env_ahd env;
 *   bk_env_ahd_init(&env, sr);
 *   bk_env_ahd_set_param(&env, BK_ENV_AHD_DECAY, 0.8f);
 *   bk_env_ahd_note_on(&env, hz, velocity);   ... later: note_off
 *   for each sample:
 *     out = osc_sample * bk_env_ahd_tick(&env);
 *   // or route it to any param:
 *   //   bk_param_modulate(&cls->params[p], base, depth * env_value)
 */
#ifndef BEKKR_ENV_AHD_H
#define BEKKR_ENV_AHD_H

#include "bekkr/core.h"
#include "bekkr/env_ad.h"   /* bk_env_trigger, bk_env_engine */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_env_ahd_param {
    BK_ENV_AHD_ATTACK = 0,      /* s, 0.0005 .. 10, default 0.05 */
    BK_ENV_AHD_ATTACK_CURVE,    /* -1 .. 1, default 0 (linear) */
    BK_ENV_AHD_DECAY,           /* s, 0.001 .. 30, default 0.2: after note-off */
    BK_ENV_AHD_DECAY_CURVE,     /* -1 .. 1, default 0 (linear) */
    BK_ENV_AHD_VELOCITY,        /* 0 .. 1, default 0: velocity → peak */
    BK_ENV_AHD_TRIGGER,         /* enum bk_env_trigger, default retrigger */
    BK_ENV_AHD_NUM_PARAMS
} bk_env_ahd_param;

typedef struct bk_env_ahd {
    float  params[BK_ENV_AHD_NUM_PARAMS];
    double sample_rate;
    bk_env_engine env;
} bk_env_ahd;

bk_status bk_env_ahd_init(bk_env_ahd *e, float sample_rate);
/* Back to idle at 0; forget held notes. */
void  bk_env_ahd_reset(bk_env_ahd *e);
void  bk_env_ahd_set_param(bk_env_ahd *e, int param, float value);
float bk_env_ahd_get_param(const bk_env_ahd *e, int param);
/* Open the gate. `frequency` identifies the note for legato
 * tracking; `velocity` 0 .. 1. */
void  bk_env_ahd_note_on(bk_env_ahd *e, float frequency, float velocity);
/* Release that note; the gate closes when no note is held. A frequency
 * that matches no held note is ignored (use _gate(0) to force a
 * release). */
void  bk_env_ahd_note_off(bk_env_ahd *e, float frequency);
/* Gate without note tracking: on opens, off closes and forgets held
 * notes. */
void  bk_env_ahd_gate(bk_env_ahd *e, int on, float velocity);
/* Nonzero while held or moving; 0 once back at idle. */
int   bk_env_ahd_active(const bk_env_ahd *e);
float bk_env_ahd_tick(bk_env_ahd *e);
void  bk_env_ahd_process(bk_env_ahd *e, float *out, int frames);

extern const bk_unit_class bk_env_ahd_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ENV_AHD_H */
