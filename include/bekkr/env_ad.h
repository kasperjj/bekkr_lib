/*
 * bk_env_ad — attack/decay envelope (control source).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Fires on every note: rises to the peak, then falls straight back to
 * zero, whatever the note length. The classic pluck/percussive shape:
 * into a VCA's gain to turn a drone into notes, into a filter cutoff for
 * per-note brightness. Short attack + medium decay = pluck; a long attack
 * makes each note swell in. Each stage has its own curve, from snappy
 * (fast then settling, negative) through linear (0) to a soft swell
 * (positive).
 *
 * Output: one control signal, 0 .. 1 (unipolar). Velocity scales the
 * peak by the `velocity` amount. The gate only triggers: note_off is
 * tracked for legato but does not shorten the envelope (see bk_env_ahd
 * and bk_env_adsr for gate-held shapes).
 *
 * Trigger modes: retrigger restarts the attack from the current level
 * (no click), reset restarts from zero (hard, like a drum), legato
 * ignores notes that overlap a held one.
 *
 * Through the generic class, note_on/note_off are the gate; there is no
 * input; `active` reports whether the envelope is still moving.
 *
 * Example (pluck a filter):
 *   bk_env_ad env;  bk_ladder flt;
 *   bk_env_ad_init(&env, sr);
 *   bk_env_ad_set_param(&env, BK_ENV_AD_DECAY, 0.3f);
 *   bk_env_ad_note_on(&env, hz, velocity);
 *   for each sample:
 *     float e = bk_env_ad_tick(&env);
 *     bk_ladder_set_param(&flt, BK_LADDER_CUTOFF,
 *         bk_param_modulate(&bk_ladder_class.params[BK_LADDER_CUTOFF],
 *                           base_cutoff, 0.5f * e));
 */
#ifndef BEKKR_ENV_AD_H
#define BEKKR_ENV_AD_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_env_ad_param {
    BK_ENV_AD_ATTACK = 0,      /* s, 0.0005 .. 10, default 0.05 */
    BK_ENV_AD_ATTACK_CURVE,    /* -1 .. 1, default 0 (linear) */
    BK_ENV_AD_DECAY,           /* s, 0.001 .. 30, default 0.2 */
    BK_ENV_AD_DECAY_CURVE,     /* -1 .. 1, default 0 (linear) */
    BK_ENV_AD_VELOCITY,        /* 0 .. 1, default 0: velocity → peak */
    BK_ENV_AD_TRIGGER,         /* enum bk_env_trigger, default retrigger */
    BK_ENV_AD_NUM_PARAMS
} bk_env_ad_param;

/* ── Shared by bk_env_ad, bk_env_ahd and bk_env_adsr ─────────────── */

/* What a new note does (each envelope's `trigger` param). */
typedef enum bk_env_trigger {
    BK_ENV_RETRIGGER = 0,  /* restart the attack from the current level */
    BK_ENV_RESET,          /* restart from zero */
    BK_ENV_LEGATO          /* notes overlapping a held note don't restart */
} bk_env_trigger;

#define BK_ENV_MAX_NOTES 16

/* The envelope engine embedded in each envelope struct. Private. */
typedef struct bk_env_engine {
    int    kind;
    int    trigger;
    double attack_inc, decay_inc, release_inc;  /* progress per sample */
    double attack_k, decay_k, release_k;        /* curve exponents */
    double sustain;                             /* 0 .. 1 of the peak */
    double velocity_amount;
    int    stage;
    double level;
    double progress;
    double from;
    double peak;
    int    finish_attack;
    int    held;
    float  notes[BK_ENV_MAX_NOTES];
} bk_env_engine;

/* ── bk_env_ad ───────────────────────────────────────────────────── */

typedef struct bk_env_ad {
    float  params[BK_ENV_AD_NUM_PARAMS];
    double sample_rate;
    bk_env_engine env;
} bk_env_ad;

bk_status bk_env_ad_init(bk_env_ad *e, float sample_rate);
/* Back to idle at 0; forget held notes. */
void  bk_env_ad_reset(bk_env_ad *e);
void  bk_env_ad_set_param(bk_env_ad *e, int param, float value);
float bk_env_ad_get_param(const bk_env_ad *e, int param);
/* Fire the envelope. `frequency` identifies the note for legato
 * tracking; `velocity` 0 .. 1. */
void  bk_env_ad_note_on(bk_env_ad *e, float frequency, float velocity);
/* Only tracks held notes (for legato); does not end the envelope. */
void  bk_env_ad_note_off(bk_env_ad *e, float frequency);
/* Gate without note tracking: on fires, off forgets held notes. */
void  bk_env_ad_gate(bk_env_ad *e, int on, float velocity);
/* Nonzero until the envelope has returned to idle. */
int   bk_env_ad_active(const bk_env_ad *e);
float bk_env_ad_tick(bk_env_ad *e);
void  bk_env_ad_process(bk_env_ad *e, float *out, int frames);

extern const bk_unit_class bk_env_ad_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ENV_AD_H */
