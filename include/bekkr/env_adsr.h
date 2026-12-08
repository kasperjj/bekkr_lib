/*
 * bk_env_adsr — attack/decay/sustain/release envelope (control source).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The classic synth envelope. On note-on it rises to the peak (attack),
 * falls to the sustain level (decay) and stays there while the note is
 * held; on note-off it falls to zero (release) from wherever it is, even
 * mid-attack. Each moving stage has its own curve, from snappy (fast
 * then settling, negative) through linear (0) to a soft swell
 * (positive). Sustain is a fraction of the peak, so velocity-scaled
 * notes sustain proportionally lower.
 *
 * Output: one control signal, 0 .. 1 (unipolar). Velocity scales the
 * peak by the `velocity` amount. The gate stays open while any note is
 * held. Trigger modes: retrigger restarts the attack from the current
 * level (no click), reset restarts from zero, legato lets overlapping
 * notes slide on without restarting the envelope (mono-synth legato).
 * Changing `sustain` while it is held moves the level at once.
 *
 * Shares param names, curve rule and gate handling with bk_env_ad and
 * bk_env_ahd. Through the generic class, note_on/note_off are the gate;
 * there is no input; `active` reports whether the envelope is held or
 * still moving.
 *
 * Example (amp + filter from one envelope):
 *   bk_env_adsr env;
 *   bk_env_adsr_init(&env, sr);
 *   bk_env_adsr_set_param(&env, BK_ENV_ADSR_SUSTAIN, 0.5f);
 *   bk_env_adsr_note_on(&env, hz, velocity);   ... later: note_off(hz)
 *   for each sample:
 *     float e = bk_env_adsr_tick(&env);
 *     out = voice_sample * e;
 *     cutoff = bk_param_modulate(&bk_ladder_class.params[BK_LADDER_CUTOFF],
 *                                base_cutoff, 0.4f * e);
 */
#ifndef BEKKR_ENV_ADSR_H
#define BEKKR_ENV_ADSR_H

#include "bekkr/core.h"
#include "bekkr/env_ad.h"   /* bk_env_trigger, bk_env_engine */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_env_adsr_param {
    BK_ENV_ADSR_ATTACK = 0,      /* s, 0.0005 .. 10, default 0.05 */
    BK_ENV_ADSR_ATTACK_CURVE,    /* -1 .. 1, default 0 (linear) */
    BK_ENV_ADSR_DECAY,           /* s, 0.001 .. 30, default 0.2 */
    BK_ENV_ADSR_DECAY_CURVE,     /* -1 .. 1, default 0 (linear) */
    BK_ENV_ADSR_SUSTAIN,         /* 0 .. 1 of the peak, default 0.7 */
    BK_ENV_ADSR_RELEASE,         /* s, 0.001 .. 30, default 0.3 */
    BK_ENV_ADSR_RELEASE_CURVE,   /* -1 .. 1, default 0 (linear) */
    BK_ENV_ADSR_VELOCITY,        /* 0 .. 1, default 0: velocity → peak */
    BK_ENV_ADSR_TRIGGER,         /* enum bk_env_trigger, default retrigger */
    BK_ENV_ADSR_NUM_PARAMS
} bk_env_adsr_param;

typedef struct bk_env_adsr {
    float  params[BK_ENV_ADSR_NUM_PARAMS];
    double sample_rate;
    bk_env_engine env;
} bk_env_adsr;

bk_status bk_env_adsr_init(bk_env_adsr *e, float sample_rate);
/* Back to idle at 0; forget held notes. */
void  bk_env_adsr_reset(bk_env_adsr *e);
void  bk_env_adsr_set_param(bk_env_adsr *e, int param, float value);
float bk_env_adsr_get_param(const bk_env_adsr *e, int param);
/* Open the gate. `frequency` identifies the note for legato tracking
 * and note_off; `velocity` 0 .. 1. */
void  bk_env_adsr_note_on(bk_env_adsr *e, float frequency, float velocity);
/* Release that note; the gate closes when no note is held. A frequency
 * that matches no held note is ignored (use _gate(0) to force a
 * release). */
void  bk_env_adsr_note_off(bk_env_adsr *e, float frequency);
/* Gate without note tracking: on opens, off closes and forgets held
 * notes. */
void  bk_env_adsr_gate(bk_env_adsr *e, int on, float velocity);
/* Nonzero while held or moving; 0 once back at idle. */
int   bk_env_adsr_active(const bk_env_adsr *e);
float bk_env_adsr_tick(bk_env_adsr *e);
void  bk_env_adsr_process(bk_env_adsr *e, float *out, int frames);

extern const bk_unit_class bk_env_adsr_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ENV_ADSR_H */
