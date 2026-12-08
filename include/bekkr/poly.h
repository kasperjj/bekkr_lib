/*
 * bk_poly — play many notes on copies of one voice.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Wraps any unit class that takes notes (a voice unit, a drum, or a
 * voice built with bk_patch) into a polyphonic instrument with voice
 * allocation, stealing, mono and legato modes, unison and stereo spread.
 * The result is again a bk_unit_class, so it can be driven by a host,
 * placed in a patch in front of effects, and so on. Time-based effects
 * (reverb, delay) belong after the poly, not inside the voice: a voice
 * is skipped once its `active` hook reports silence.
 *
 *   const bk_unit_class *voice = ...;               // e.g. a built patch
 *   const bk_unit_class *synth = bk_poly_build(voice, 8, "synth", "Synth");
 *   void *s = bk_unit_new(synth, 48000.0f);
 *   synth->note_on(s, bk_note_to_hz(60), 0.8f);
 *   synth->note_on(s, bk_note_to_hz(64), 0.8f);
 *   synth->process(s, NULL, (float *[]){ left, right }, frames);
 *   synth->note_off(s, bk_note_to_hz(60));
 *
 * ── Params ───────────────────────────────────────────────────────────
 *
 * The voice's own params come first, with the same indices, ids and
 * ranges as in the voice class (so BK_<VOICE>_* enums work unchanged);
 * setting one sets it on every voice. The poly's params follow; find
 * them with bk_poly_param_index(cls, BK_POLY_*).
 *
 * ── Allocation ───────────────────────────────────────────────────────
 *
 * Notes are identified by the frequency passed to note_on/note_off. In
 * poly mode each note takes `unison` voices (a "slot"). A new note goes,
 * in order of preference, to: the slot already playing that frequency
 * (retriggered), a free slot (round robin; its voices are reset first,
 * so nothing glides in from an old note), or a stolen slot chosen by
 * `steal`. A stolen voice is retriggered (note_off then note_on), so
 * voices whose envelopes restart from their current level do not click.
 *
 * Mono and legato modes play one slot. Held notes are kept on a stack;
 * `priority` picks which one sounds (last, lowest or highest), and
 * releasing it falls back to the next. Mono retriggers on every change
 * (note_off old, then note_on new); legato sends note_on new before
 * note_off old, so voices that support it (e.g. an envelope with legato
 * triggering, an oscillator with glide) slide without restarting.
 *
 * This relies on the note contract in core.h: note_off(f) releases only
 * the note started with f.
 *
 * ── Unison ───────────────────────────────────────────────────────────
 *
 * With unison > 1 every note plays on several voices detuned across
 * `unison_detune` cents (outer voices at ± half) and panned across
 * `unison_spread`. The sum is scaled by 1/sqrt(unison) to hold the level.
 *
 * ── Output ───────────────────────────────────────────────────────────
 *
 * Always stereo. A mono voice (or one whose second output is a control
 * port) is panned; a stereo voice is balanced. Voice inputs, if any, are
 * fed the poly's inputs (all voices hear the same input).
 *
 * ── Chords ───────────────────────────────────────────────────────────
 *
 * bk_poly_set_chord() moves the chord last set this way to a new set of
 * frequencies with the least motion: common tones stay, the remaining
 * voices move to their nearest new notes using legato transitions (so
 * gliding voices glide), extra notes are added and missing ones
 * released. This is how a chord pad follows a progression; see
 * bekkr/harmony.h for building and voicing the chords.
 */
#ifndef BEKKR_POLY_H
#define BEKKR_POLY_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Most voices a poly can be built with. */
#define BK_POLY_MAX_VOICES 64
/* Most notes the mono/legato stack remembers. */
#define BK_POLY_MAX_HELD 32

typedef enum bk_poly_param {
    BK_POLY_VOICES = 0,     /* int, 1 .. max voices, default max: voices in use */
    BK_POLY_MODE,           /* enum bk_poly_mode, default poly */
    BK_POLY_PRIORITY,       /* enum bk_poly_priority, default last (mono/legato) */
    BK_POLY_STEAL,          /* enum bk_poly_steal, default released first */
    BK_POLY_UNISON,         /* int, 1 .. 8, default 1: voices per note */
    BK_POLY_UNISON_DETUNE,  /* cents, 0 .. 100, default 20: total detune spread */
    BK_POLY_UNISON_SPREAD,  /* 0 .. 1, default 0.5: stereo spread of unison voices */
    BK_POLY_NUM_PARAMS
} bk_poly_param;

typedef enum bk_poly_mode {
    BK_POLY_MODE_POLY = 0,
    BK_POLY_MODE_MONO,      /* one note, retriggered on every change */
    BK_POLY_MODE_LEGATO     /* one note, overlapping changes slide */
} bk_poly_mode;

typedef enum bk_poly_priority {
    BK_POLY_PRIORITY_LAST = 0,
    BK_POLY_PRIORITY_LOW,
    BK_POLY_PRIORITY_HIGH
} bk_poly_priority;

typedef enum bk_poly_steal {
    BK_POLY_STEAL_RELEASED = 0,  /* oldest released note, else oldest held */
    BK_POLY_STEAL_OLDEST,        /* oldest note, held or not */
    BK_POLY_STEAL_QUIETEST,      /* lowest recent output level */
    BK_POLY_STEAL_NONE           /* drop new notes when all voices are busy */
} bk_poly_steal;

/* Build a polyphonic class from `voice` (which must have note_on and
 * must outlive the result) with room for `max_voices` voices
 * (1 .. BK_POLY_MAX_VOICES). id/name may be NULL ("poly"). Returns NULL
 * on invalid arguments or allocation failure. */
const bk_unit_class *bk_poly_build(const bk_unit_class *voice, int max_voices,
                                   const char *id, const char *name);

/* Release a class from bk_poly_build. Free its instances first. */
void bk_poly_class_free(const bk_unit_class *cls);

/* The voice class a poly was built from, or NULL if `cls` is not a poly. */
const bk_unit_class *bk_poly_voice(const bk_unit_class *cls);

/* Index of a poly param in a built class, or -1 if `cls` is not a poly. */
int bk_poly_param_index(const bk_unit_class *cls, bk_poly_param param);

/* Move the current chord to `freqs` (n notes, 0 releases it) with the
 * least motion; see "Chords" above. In mono/legato modes the chord
 * replaces the held notes and `priority` picks the one that sounds. */
void bk_poly_set_chord(void *poly, const float *freqs, int n, float velocity);

/* Release every note (voices finish their release). */
void bk_poly_all_notes_off(void *poly);

/* Number of voices currently processing. */
int bk_poly_voices_sounding(const void *poly);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_POLY_H */
