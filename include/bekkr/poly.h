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
 * so nothing glides in from an old note) while fewer than `voices` are
 * in use, or a stolen slot chosen by `steal`. A stolen voice is
 * retriggered (note_off then note_on), so voices whose envelopes restart
 * from their current level do not click; with `steal_glide` a stolen
 * held voice instead slides to the new note (note_on new, then note_off
 * old), so gliding voices smear one chord into the next.
 *
 * `voices` can change while playing: lowering it releases the excess
 * held notes, chosen by `steal` (with steal none: the newest), and lets
 * their tails ring; raising it frees voices for new notes. Changing
 * `unison` or `mode` releases every note and regroups the voices.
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
 * ── Stereo placement ─────────────────────────────────────────────────
 *
 * Output is always stereo. Each note gets a place in the field when it
 * starts, chosen by `pan_mode` and scaled by `pan_amount` (see
 * bk_poly_pan); unison voices spread around that place. A note moved by
 * legato or a chord change keeps its place (in pitch mode it follows the
 * new pitch). A mono voice (or one whose second output is a control
 * port) is panned with a constant-power law (cos/sin: a centred voice is
 * -3 dB on each side, and loudness holds wherever it sits); a stereo
 * voice is balanced (centre unchanged, the far side fades).
 *
 * ── Per-voice signals ────────────────────────────────────────────────
 *
 * A voice can ask for per-voice control signals by declaring control
 * inputs with these ids (in a patch: bk_patch_add_port(b, 0,
 * &bk_voice_pitch_port), then connect or modulate from BK_PATCH_IO):
 *
 *   voice_pitch     octaves from C4 (261.63 Hz), -5 .. 5: key tracking
 *   voice_pan       the voice's place, -1 (left) .. 1 (right)
 *   voice_random    a random value per note and voice, -1 .. 1 (seeded)
 *   voice_velocity  the note's velocity, 0 .. 1
 *   voice_gate      1 while the note is held, 0 after note_off
 *
 * The poly fills them for each voice; they do not appear as poly inputs.
 * Other voice inputs are poly inputs, heard by every voice. A voice that
 * takes voice_pan places itself: the poly then mixes it unpanned (it
 * should have stereo outputs). For key tracking, bk_voice_pitch_depth()
 * gives the modulation depth for a given tracking amount.
 *
 * Voices without an `active` hook stop as soon as they are released.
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
    BK_POLY_VOICES = 0,     /* int, 1 .. max voices, default max: voices that may sound */
    BK_POLY_MODE,           /* enum bk_poly_mode, default poly */
    BK_POLY_PRIORITY,       /* enum bk_poly_priority, default last (mono/legato) */
    BK_POLY_STEAL,          /* enum bk_poly_steal, default released first */
    BK_POLY_UNISON,         /* int, 1 .. 8, default 1: voices per note */
    BK_POLY_UNISON_DETUNE,  /* cents, 0 .. 100, default 20: total detune spread */
    BK_POLY_UNISON_SPREAD,  /* 0 .. 1, default 0.5: stereo spread of unison voices */
    BK_POLY_PAN_MODE,       /* enum bk_poly_pan, default centre: where each note sits */
    BK_POLY_PAN_AMOUNT,     /* 0 .. 1, default 0.5: width of the note placement */
    BK_POLY_STEAL_GLIDE,    /* bool, default 0: stolen voices slide to the new note */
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

typedef enum bk_poly_pan {
    BK_POLY_PAN_CENTRE = 0,  /* every note in the middle */
    BK_POLY_PAN_ALTERNATE,   /* successive notes left, right, left, ... */
    BK_POLY_PAN_SPREAD,      /* each voice has a fixed place across the field */
    BK_POLY_PAN_RANDOM,      /* a random place per note (seeded) */
    BK_POLY_PAN_PITCH        /* low notes left, high notes right (±3 octaves around C4) */
} bk_poly_pan;

typedef enum bk_poly_steal {
    BK_POLY_STEAL_RELEASED = 0,  /* oldest released note, else oldest held */
    BK_POLY_STEAL_OLDEST,        /* oldest note, held or not */
    BK_POLY_STEAL_QUIETEST,      /* lowest recent output level */
    BK_POLY_STEAL_NONE,          /* drop new notes when all voices are busy */
    BK_POLY_STEAL_NEWEST,        /* the latest note: earlier notes hold like a drone */
    BK_POLY_STEAL_HIGHEST,       /* the highest note: the bass is safe */
    BK_POLY_STEAL_LOWEST         /* the lowest note: the top line is safe */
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

/* Assign notes to voices directly: slot i (a voice, or `unison` voices)
 * plays freqs[i]; 0 or a negative value releases it, as do slots past
 * n. Unlike bk_poly_set_chord nothing is paired by pitch, so voices keep
 * fixed roles (and may cross while gliding) and doubled notes stay
 * doubled. Changes use legato transitions. Poly mode only. */
void bk_poly_set_voices(void *poly, const float *freqs, int n, float velocity);

/* Release every note (voices finish their release). */
void bk_poly_all_notes_off(void *poly);

/* Number of voices currently processing. */
int bk_poly_voices_sounding(const void *poly);

/* Per-voice signal inputs (see "Per-voice signals"). */
extern const bk_port_info bk_voice_pitch_port;
extern const bk_port_info bk_voice_pan_port;
extern const bk_port_info bk_voice_random_port;
extern const bk_port_info bk_voice_velocity_port;
extern const bk_port_info bk_voice_gate_port;

/* Modulation depth (for bk_patch_modulate from voice_pitch) that makes
 * `info` track the played note: for a log param, amount 1 moves it one
 * octave per octave played (full key tracking), 0.5 half that; for a
 * linear param, `amount` is param units per octave. */
float bk_voice_pitch_depth(const bk_param_info *info, float amount);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_POLY_H */
