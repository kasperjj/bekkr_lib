/*
 * bk_library — sound worlds as data: patches, instruments, mixers,
 * sound effects, sequences and engine setups in one JSON document, for
 * games to load and for tools to edit and save.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A library is a JSON document (bekkr/json.h; comments and trailing
 * commas allowed) of named items:
 *
 *   {
 *     "bekkr": 1,
 *     "items": {
 *       "acid":  { "kind": "patch", "nodes": { ... }, "wires": [ ... ], ... },
 *       "bass":  { "kind": "poly", "voice": "acid", "voices": 4 },
 *       "main":  { "kind": "mixer", "strips": { ... } },
 *       "verse": { "kind": "sequence", "mixer": "main", "notes": [ ... ] },
 *       "game":  { "kind": "engine", "root": "main", "players": { ... } }
 *     }
 *   }
 *
 * Kinds: unit (a built-in or custom unit with its own defaults), preset
 * (the chord instruments and sound effect recipes), sampler, patch,
 * poly, mixer, sfx (a bk_sfx effect set), sequence, score (how to
 * compose a sequence, afresh every pass) and engine. Items
 * refer to each other, and to params and ports, by name, never by
 * index; values are in the params' own units, and enum params take
 * their choice names. docs/format.md describes every kind and field.
 *
 * The document is what is saved: building never changes it, and keys a
 * builder doesn't read are kept as they are, so a tool can store what
 * it likes (by convention under "ui") and a game can ignore it. Unknown
 * keys are reported as warnings, which catches typos.
 *
 * Games load once and build what they need:
 *   bk_library *lib = bk_library_load(text, len, &resolver, &err);
 *   bk_engine *e = bk_library_engine(lib, "game", 48000.0f);
 *   int sfx = bk_library_strip(lib, "main", "sfx");
 *   int coin = bk_library_effect(lib, "effects", "coin");
 *   ...
 *   bk_engine_free(e);
 *   bk_library_free(lib);
 *
 * Tools edit the document (bk_library_doc) with the bk_json functions,
 * call bk_library_reset after freeing the instances they made, build
 * again, and save with bk_library_save.
 *
 * Classes are built on first use and kept: an item asked for twice is
 * built once, and an item used by several others is shared. They
 * belong to the library: free every instance and engine made from them
 * before bk_library_reset or bk_library_free. Not for the audio thread.
 */
#ifndef BEKKR_LIBRARY_H
#define BEKKR_LIBRARY_H

#include <stddef.h>

#include "bekkr/core.h"
#include "bekkr/engine.h"
#include "bekkr/json.h"
#include "bekkr/sampler.h"
#include "bekkr/sequence.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_LIBRARY_VERSION 1

/* Where the library finds what isn't in the document. Both callbacks
 * are optional; what they return must outlive the library. */
typedef struct bk_library_resolver {
    void *user;
    /* A unit class for a name that is neither an item nor a built-in
     * unit: the host's own units. NULL if unknown. */
    const bk_unit_class *(*unit)(void *user, const char *name);
    /* The sample a sampler item names (a file name, an asset id: the
     * host decides). NULL if missing. */
    const bk_sample *(*sample)(void *user, const char *name);
} bk_library_resolver;

typedef struct bk_library bk_library;

/* An empty library: { "bekkr": 1, "items": {} }. `resolver` may be NULL. */
bk_library *bk_library_new(const bk_library_resolver *resolver);
/* Reads a library from JSON text. NULL if the text isn't JSON, or isn't a
 * library (err says where and why). Items are checked when built. */
bk_library *bk_library_load(const char *text, size_t len, const bk_library_resolver *resolver,
                            bk_json_error *err);
/* Frees the library and every class it built (free their instances and
 * engines first). */
void bk_library_free(bk_library *lib);

/* The document, to read or edit. After editing, bk_library_reset before
 * building again. */
bk_json *bk_library_doc(bk_library *lib);
/* An item by name, or NULL. */
bk_json *bk_library_item(bk_library *lib, const char *name);
/* The document as indented JSON (malloc'd; free() it). */
char *bk_library_save(const bk_library *lib, size_t *len);

/* Forgets every built class (free their instances first), so the next
 * build follows the document as it is now. */
void bk_library_reset(bk_library *lib);

/* ── Building ─────────────────────────────────────────────────────── */

/* The class of a unit, preset, sampler, patch, poly, mixer or sfx item,
 * built (with what it uses) on first use. NULL on error: see
 * bk_library_error. Owned by the library. A unit, preset, sampler or
 * poly item with "params" is a class of its own that sets them on
 * init: it plays like the original, but type-specific calls (e.g.
 * bk_poly_voice) don't see through it. */
const bk_unit_class *bk_library_class(bk_library *lib, const char *name);
/* A new sequence from a sequence item (or pass 0 of a score), yours to
 * free or hand on (e.g. to bk_engine_queue). NULL on error. */
bk_sequence *bk_library_sequence(bk_library *lib, const char *name);
/* A new engine from an engine item: its root built and instanced, its
 * players, macros, tempo and starting sequences set up (and playing, if
 * the item says so). Free it with bk_engine_free before the library.
 * NULL on error. */
bk_engine *bk_library_engine(bk_library *lib, const char *name, float sample_rate);

/* The last error, with where it is in the document, e.g.
 * "items.acid.wires.2: no port 'outt' on node 'osc'"; "" if none. */
const char *bk_library_error(const bk_library *lib);
/* Warnings from building so far (unknown keys, values out of range),
 * one per line; "" if none. bk_library_reset clears them. */
const char *bk_library_warnings(const bk_library *lib);
/* Builds every item (engines at 48 kHz, then freed) and reports each
 * one that fails, a line each, into `report` (may be NULL). Returns the
 * number that failed. Good for tools and for a game's asset checks. */
int bk_library_check(bk_library *lib, char *report, size_t size);

/* ── Scores: music composed afresh every pass ─────────────────────── */
/* A score item describes how to compose: a progression from a Markov
 * chain, a melody from motifs in a form, an euclidean groove, a walking
 * bass, automation, with transforms. Every pass of it is composed anew
 * from its seed and the pass number: pass n is always the same music,
 * pass n + 1 a new take that keeps whatever the score holds fixed. */

/* Pass `pass` of a score, as a new sequence (yours). NULL on error.
 * bk_library_sequence on a score gives pass 0. */
bk_sequence *bk_library_compose(bk_library *lib, const char *score, uint32_t pass);
/* Starts `player` of `e` on pass 0 of `score` at `when`, and has
 * bk_library_update keep it fed: each time a pass takes over, the next
 * one is composed and queued to follow at the loop. NULL `score` stops
 * following (what plays keeps looping). Engine items whose players name
 * a "score" start this way by themselves. 1 on success, 0 on error. */
int bk_library_play_score(bk_library *lib, bk_engine *e, int player, const char *score, double when);
/* Call from the game thread, e.g. once a frame: composes and queues the
 * next pass for every player of `e` following a score (only while the
 * transport plays), and frees what the engine is done with
 * (bk_engine_collect). Composing takes well under a millisecond for
 * typical scores. Returns how many scores failed to compose (they stop
 * following; bk_library_error says why). */
int bk_library_update(bk_library *lib, bk_engine *e);
/* The pass playing (or about to) on a following player; 0 otherwise. */
uint32_t bk_library_score_pass(const bk_library *lib, const bk_engine *e, int player);

/* ── Synths: the menus, for tools ─────────────────────────────────── */
/* A synth item is a fixed synth architecture described musically (two
 * oscillators, sub, noise, two filters, envelopes, LFOs, a modulation
 * matrix, macros, voicing and an effects chain; docs/format.md). It
 * builds into an ordinary instrument class whose params are its knobs,
 * named "<section>.<param>": "osc_a.level", "filter1.cutoff",
 * "mod3.amount", "fx2.mix", "macro1", "voice.unison". Setting one
 * plays at once; the choices (types, routing, octave, matrix sources
 * and targets) are build-time. Tools list the choices here. */
typedef enum bk_synth_slot { BK_SYNTH_OSC = 0, BK_SYNTH_FILTER, BK_SYNTH_FX } bk_synth_slot;

int bk_synth_type_count(bk_synth_slot slot);
/* Type i's id (as in the file, e.g. "stacked_saw", "lp24", "delay"),
 * display name and unit; NULL out of range. */
const char *bk_synth_type_id(bk_synth_slot slot, int i);
const char *bk_synth_type_name(bk_synth_slot slot, int i);
const bk_unit_class *bk_synth_type_unit(bk_synth_slot slot, int i);
/* The index of type `id`, or -1. */
int bk_synth_type_find(bk_synth_slot slot, const char *id);
/* Nonzero if the type's unit param `param` is a knob of that section
 * (the synth drives the others itself, e.g. an oscillator's frequency). */
int bk_synth_type_shows(bk_synth_slot slot, int i, const char *param);
/* Modulation sources: "amp", "env2", "env3", "lfo1", "lfo2", "velocity",
 * "key", "random", "macro1" .. "macro4". */
int bk_synth_source_count(void);
const char *bk_synth_source(int i);

/* ── Names to indices, for running ────────────────────────────────── */

/* The event target of strip `strip` of mixer item `mixer` (the strip
 * index), or -1. */
int bk_library_strip(bk_library *lib, const char *mixer, const char *strip);
/* The player / macro index of a name in engine item `engine`, or -1. */
int bk_library_player(bk_library *lib, const char *engine, const char *player);
int bk_library_macro(bk_library *lib, const char *engine, const char *macro);
/* The effect index (trigger param) of `effect` in sfx item `sfx`, or -1. */
int bk_library_effect(bk_library *lib, const char *sfx, const char *effect);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_LIBRARY_H */
