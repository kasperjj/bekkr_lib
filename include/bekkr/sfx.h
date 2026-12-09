/*
 * bk_sfx — a unit that plays sound effects: a pool of one-shot voices
 * with priorities, voice limits, cooldowns, per-trigger variation and 2D
 * placement.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Build it from a list of effects, each a note-driven unit class: a
 * synthesized recipe (bekkr/sfx_recipes.h), a patch of your own, or a
 * sampler class (bk_sampler_build). The result is a unit class with a
 * stereo output; put it in a mixer as a source channel, so effects get
 * a fader, sends, and can duck the music through a sidechain.
 *
 * Fire an effect with a BK_EVENT_TRIGGER event (bk_engine_sfx from the
 * game): which effect, where it happened relative to the listener (x to
 * the right, y away; world units), a pitch offset and a velocity. Each
 * trigger is varied a little (pitch and level spread), so repeats don't
 * sound identical, and placed:
 *   pan      from the direction (x over the distance; near the listener,
 *            within ref_distance, sounds spread toward the middle)
 *   level    falls with distance past ref_distance (inverse distance,
 *            shaped by rolloff); beyond max_distance it isn't played
 *   air      far sounds get darker (a low-pass closing with distance)
 * Effects marked not spatial play centered at full level (UI sounds).
 *
 * Voices: each effect has `max_instances` copies; a trigger past that
 * takes over its own oldest. The `voices` param caps the total sounding
 * at once (a CPU budget): past it, a trigger takes over the oldest voice
 * of the lowest priority at or below its own, or isn't played if every
 * sounding voice outranks it. A voice taken over fades out in 3 ms
 * first, so nothing clicks. A trigger within `cooldown` seconds of the
 * last one of the same effect is ignored, so a burst of identical events
 * doesn't turn into noise.
 *
 * Musical effects (musical = 1) are tuned to the music: the pitch is
 * moved to the nearest tone of the chord in the transport's harmony (see
 * bk_transport) when there is one.
 *
 * Example:
 *   bk_sfx_builder *b = bk_sfx_builder_new("sfx", "Sound Effects", 24);
 *   const bk_unit_class *coin_voice = bk_sfx_recipe_build(BK_SFX_COIN);
 *   bk_sfx_def coin = bk_sfx_recipe_def(BK_SFX_COIN, coin_voice);
 *   int c = bk_sfx_add(b, "coin", &coin);   // musical, not placed
 *   const bk_unit_class *sfx = bk_sfx_build(b);
 *   ...
 *   bk_engine_sfx(e, sfx_strip, c, 0.0f, 0.0f, 0.0f, 0.9f, BK_NEXT_SIXTEENTH);
 */
#ifndef BEKKR_SFX_H
#define BEKKR_SFX_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_SFX_MAX_EFFECTS 64
#define BK_SFX_MAX_VOICES  128

typedef struct bk_sfx_def {
    const bk_unit_class *voice;   /* note-driven, no inputs, 1 or 2 audio outputs */
    float key;            /* the note it plays at with no pitch offset (default 60) */
    float level;          /* dB, -60 .. 12 (default 0) */
    int   max_instances;  /* copies sounding at once, 1 .. 32 (default 4) */
    float cooldown;       /* s between triggers, 0 .. 10 (default 0.03) */
    int   priority;       /* higher wins when the voice budget is full (default 0) */
    float pitch_spread;   /* semitones, ± per trigger, 0 .. 12 (default 0.3) */
    float level_spread;   /* dB, ± per trigger, 0 .. 12 (default 1) */
    float length;         /* s from trigger to note-off; 0: none (default 0.1) */
    float tail;           /* s a voice may ring after note-off, if its unit can't
                             say when it is done (default 2) */
    int   spatial;        /* placed by x, y (default 1) */
    int   musical;        /* tuned to the chord (default 0) */
} bk_sfx_def;

#define BK_SFX_DEF_DEFAULT { NULL, 60.0f, 0.0f, 4, 0.03f, 0, 0.3f, 1.0f, 0.1f, 2.0f, 1, 0 }

typedef enum bk_sfx_param {
    BK_SFX_LEVEL = 0,      /* dB, -60 .. 12, default 0 */
    BK_SFX_VOICES,         /* 1 .. pool size, default the pool size */
    BK_SFX_REF_DISTANCE,   /* world units, 0.1 .. 100, default 2: full level within */
    BK_SFX_MAX_DISTANCE,   /* world units, 1 .. 10000, default 60: silent beyond */
    BK_SFX_ROLLOFF,        /* 0 .. 3, default 1: how fast level falls with distance */
    BK_SFX_AIR,            /* 0 .. 1, default 0.6: how dark far sounds get */
    BK_SFX_WIDTH,          /* 0 .. 1, default 1: how far sounds pan */
    BK_SFX_NUM_GLOBAL_PARAMS
    /* then one "<effect>.level" param per effect, dB */
} bk_sfx_param;

typedef struct bk_sfx_builder bk_sfx_builder;

/* `voices`: the pool size, 1 .. BK_SFX_MAX_VOICES (the total of the
 * effects' max_instances is capped to it). */
bk_sfx_builder *bk_sfx_builder_new(const char *id, const char *name, int voices);
void bk_sfx_builder_free(bk_sfx_builder *b);
/* Error message of the last failure. */
const char *bk_sfx_error(const bk_sfx_builder *b);
/* Adds an effect (name: letters, digits, '_' or '-'). Returns its index
 * (the trigger's param), or -1. */
int  bk_sfx_add(bk_sfx_builder *b, const char *name, const bk_sfx_def *def);
/* Builds; NULL on error (the builder is kept). On success the builder
 * is consumed. */
const bk_unit_class *bk_sfx_build(bk_sfx_builder *b);
void bk_sfx_class_free(const bk_unit_class *cls);

/* Index of an effect by name, or -1. */
int  bk_sfx_effect(const bk_unit_class *cls, const char *name);
/* Param index of an effect's level, or -1. */
int  bk_sfx_level_param(const bk_unit_class *cls, int effect);

/* Audio thread: fire effect `effect` (as a BK_EVENT_TRIGGER would). */
void bk_sfx_trigger(void *sfx, int effect, float x, float y, float pitch, float velocity);
/* Voices sounding now. */
int  bk_sfx_voices_sounding(const void *sfx);
/* Triggers so far that were ignored (cooldown, too far, outranked). */
int  bk_sfx_skipped(const void *sfx);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SFX_H */
