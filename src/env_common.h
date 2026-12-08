/*
 * Private: the envelope engine shared by env_ad, env_ahd and env_adsr.
 * Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * One state machine (idle → attack → decay → sustain → release) drives
 * all three envelopes; each unit picks a kind:
 *
 *   DSP_ENV_AD    attack, then decay to 0. The gate only triggers.
 *   DSP_ENV_AHD   attack, hold at the peak while the gate is held, decay
 *                 to 0 on gate off. A gate off during the attack lets
 *                 the attack finish first, so short notes still reach
 *                 the peak.
 *   DSP_ENV_ADSR  attack, decay to the sustain level, hold while the
 *                 gate is held, release to 0. Gate off releases at once
 *                 from wherever the envelope is.
 *
 * Curves: every stage's progress p (0 .. 1) is bent as p^k with
 * k = 2^(3·curve), curve −1 .. 1. Negative curves move fast at the start
 * of the stage and settle slowly (snappy, exponential-like); 0 is a
 * straight line; positive curves start slowly and finish fast (a soft
 * swell). The same rule holds for rising and falling stages.
 *
 * Gate: note_on/note_off keep a small stack of held notes, so legato
 * playing can tell an overlapping note from a fresh one. The gate is on
 * while any note is held; a note_off for a note not held is ignored.
 */
#ifndef BEKKR_ENV_COMMON_H
#define BEKKR_ENV_COMMON_H

#include <math.h>

#include "internal.h"
#include "bekkr/env_ad.h"

enum { DSP_ENV_AD = 0, DSP_ENV_AHD, DSP_ENV_ADSR };

enum {
    DSP_ENV_IDLE = 0,
    DSP_ENV_ATTACK,
    DSP_ENV_DECAY,
    DSP_ENV_SUSTAIN,
    DSP_ENV_RELEASE
};

/* Trigger modes: the values of each envelope's `trigger` param. */
enum {
    DSP_ENV_RETRIGGER = BK_ENV_RETRIGGER,
    DSP_ENV_RESET = BK_ENV_RESET,
    DSP_ENV_LEGATO = BK_ENV_LEGATO
};

#define DSP_ENV_TRIGGER_LABELS { "Retrigger", "Reset", "Legato" }
#define DSP_ENV_MAX_NOTES BK_ENV_MAX_NOTES

/* Shared param descriptions, so the three envelopes read the same. */
#define DSP_ENV_ATTACK_INFO \
    { "attack", "Attack", "s", \
      "Time to rise to the peak after the gate opens.", \
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0005f, 10.0f, 0.05f, 0, NULL }
#define DSP_ENV_CURVE_INFO(id, name, stage) \
    { id, name, "", \
      "Shape of the " stage ": negative moves fast then settles slowly " \
      "(snappy), 0 is a straight line, positive starts slowly and " \
      "finishes fast (a soft swell).", \
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 0.0f, 0, NULL }
#define DSP_ENV_VELOCITY_INFO \
    { "velocity", "Velocity", "", \
      "How much note velocity scales the peak: 0 ignores velocity, 1 " \
      "makes the peak equal to the velocity.", \
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL }
#define DSP_ENV_TRIGGER_INFO(choices) \
    { "trigger", "Trigger", "", \
      "What a new note does. Retrigger restarts the attack from the " \
      "current level (no click); reset restarts from zero (hard, punchy); " \
      "legato only restarts when no other note is held.", \
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, choices }

typedef bk_env_engine dsp_env;

/* curve −1 .. 1 → exponent 2^(3·curve). */
static inline double dsp_env_curve_k(double curve) {
    return exp2(3.0 * curve);
}

static inline double dsp_env_shape(double p, double k) {
    if (p <= 0.0) return 0.0;
    if (p >= 1.0) return 1.0;
    return k == 1.0 ? p : pow(p, k);
}

/* Stage length in seconds → progress per sample. */
static inline double dsp_env_inc(double seconds, double sample_rate) {
    return 1.0 / (seconds * sample_rate);
}

static inline void dsp_env_reset(dsp_env *e) {
    e->stage = DSP_ENV_IDLE;
    e->level = 0.0;
    e->progress = 0.0;
    e->from = 0.0;
    e->peak = 1.0;
    e->finish_attack = 0;
    e->held = 0;
}

static inline void dsp_env_enter(dsp_env *e, int stage) {
    e->stage = stage;
    e->progress = 0.0;
    e->from = e->level;
}

/* Gate on: start (or legato-continue) the attack. */
static inline void dsp_env_gate_on(dsp_env *e, float velocity) {
    int was_held = e->held > 0;
    e->finish_attack = 0;
    if (e->trigger == DSP_ENV_LEGATO && was_held && e->stage != DSP_ENV_IDLE)
        return;
    double v = velocity != velocity ? 1.0 : bk_clampd(velocity, 0.0, 1.0);
    e->peak = 1.0 - e->velocity_amount * (1.0 - v);
    if (e->trigger == DSP_ENV_RESET) e->level = 0.0;
    e->stage = DSP_ENV_ATTACK;
    if (e->level < e->peak && e->peak > 0.0) {
        /* Join the attack curve where the current level lies, so a
         * retrigger continues smoothly and takes only the remaining
         * part of the attack time. */
        e->from = 0.0;
        e->progress = pow(e->level / e->peak, 1.0 / e->attack_k);
    } else {
        e->from = e->level;
        e->progress = 0.0;
    }
}

/* Gate off: release (kind-specific). */
static inline void dsp_env_gate_off(dsp_env *e) {
    switch (e->kind) {
    case DSP_ENV_AHD:
        if (e->stage == DSP_ENV_ATTACK) e->finish_attack = 1;
        else if (e->stage == DSP_ENV_SUSTAIN) dsp_env_enter(e, DSP_ENV_RELEASE);
        break;
    case DSP_ENV_ADSR:
        if (e->stage != DSP_ENV_IDLE && e->stage != DSP_ENV_RELEASE)
            dsp_env_enter(e, DSP_ENV_RELEASE);
        break;
    default:
        break;  /* AD: the gate only triggers */
    }
}

static inline void dsp_env_note_on(dsp_env *e, float freq, float velocity) {
    dsp_env_gate_on(e, velocity);
    if (e->held == DSP_ENV_MAX_NOTES) {   /* drop the oldest */
        for (int i = 1; i < DSP_ENV_MAX_NOTES; i++) e->notes[i - 1] = e->notes[i];
        e->held--;
    }
    e->notes[e->held++] = freq;
}

static inline void dsp_env_note_off(dsp_env *e, float freq) {
    int found = -1;
    for (int i = e->held - 1; i >= 0; i--)
        if (bk_same_note(e->notes[i], freq)) { found = i; break; }
    if (found < 0) return;   /* not a held note: ignore (note contract) */
    for (int i = found + 1; i < e->held; i++) e->notes[i - 1] = e->notes[i];
    e->held--;
    if (e->held == 0) dsp_env_gate_off(e);
}

/* Direct gate, bypassing note tracking. Off releases every held note. */
static inline void dsp_env_gate(dsp_env *e, int on, float velocity) {
    if (on) {
        dsp_env_gate_on(e, velocity);
        if (e->held == 0) e->notes[e->held++] = -1.0f;
    } else {
        e->held = 0;
        dsp_env_gate_off(e);
    }
}

static inline double dsp_env_tick(dsp_env *e) {
    switch (e->stage) {
    case DSP_ENV_ATTACK:
        e->progress += e->attack_inc;
        if (e->progress >= 1.0) {
            e->level = e->peak;
            if (e->kind == DSP_ENV_AHD && !e->finish_attack && e->held > 0)
                dsp_env_enter(e, DSP_ENV_SUSTAIN);
            else if (e->kind == DSP_ENV_AHD)
                dsp_env_enter(e, DSP_ENV_RELEASE);
            else
                dsp_env_enter(e, DSP_ENV_DECAY);
            e->finish_attack = 0;
        } else {
            e->level = e->from + (e->peak - e->from) * dsp_env_shape(e->progress, e->attack_k);
        }
        break;
    case DSP_ENV_DECAY: {
        double to = e->kind == DSP_ENV_ADSR ? e->sustain * e->peak : 0.0;
        e->progress += e->decay_inc;
        if (e->progress >= 1.0) {
            e->level = to;
            if (e->kind == DSP_ENV_ADSR) dsp_env_enter(e, DSP_ENV_SUSTAIN);
            else dsp_env_enter(e, DSP_ENV_IDLE);
        } else {
            e->level = e->from + (to - e->from) * dsp_env_shape(e->progress, e->decay_k);
        }
        break;
    }
    case DSP_ENV_SUSTAIN:
        e->level = e->kind == DSP_ENV_ADSR ? e->sustain * e->peak : e->peak;
        break;
    case DSP_ENV_RELEASE:
        /* AHD's falling stage is its decay; ADSR's is the release. */
        e->progress += e->release_inc;
        if (e->progress >= 1.0) {
            e->level = 0.0;
            dsp_env_enter(e, DSP_ENV_IDLE);
        } else {
            e->level = e->from * (1.0 - dsp_env_shape(e->progress, e->release_k));
        }
        break;
    default:
        e->level = 0.0;
        break;
    }
    return e->level;
}

#endif /* BEKKR_ENV_COMMON_H */
