/*
 * bk_sequence — notes and parameter automation on a beat timeline, and
 * a player that turns them into sample-accurate events.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A sequence is plain data: notes (start and length in beats, key,
 * velocity, event target) and automation lanes (breakpoints for one
 * param of one target, stepped, linear or smooth between them), with a
 * length in beats. Positions are in beats, so tempo changes cost
 * nothing. Build and change sequences off the audio thread; the tools in
 * bekkr/compose.h generate and transform them.
 *
 * bk_sequence_player plays one sequence against the host's transport.
 * Each block, bk_sequence_player_render() returns the block's events,
 * frame-stamped and sorted, ready for bk_unit_process_events(); it
 * releases every note it started, at its end, when the transport stops
 * or jumps, and when a note's key is re-struck while still sounding.
 * Automation is sent at breakpoints exactly and along ramps every
 * `resolution` frames (default 32), only when the value changes.
 *
 * Handing over a new sequence while playing: bk_sequence_player_queue()
 * from any thread, switching at once or at the end of the current loop.
 * The player owns a queued sequence until it gives it back through
 * bk_sequence_player_retired(); never change a sequence after queueing
 * it. Queue a clone to change a playing pattern:
 *
 *   bk_sequence *next = bk_sequence_clone(pattern);
 *   bk_seq_humanize(next, 0.02, 0.1f, seed++);
 *   bk_sequence *unused = bk_sequence_player_queue(p, next, BK_SEQ_SWITCH_AT_LOOP);
 *   bk_sequence_free(unused);                    // a queued one that never played
 *   bk_sequence *old;
 *   while ((old = bk_sequence_player_retired(p))) bk_sequence_free(old);
 *
 * Example (audio thread):
 *   bk_event ev[256];
 *   int n = bk_sequence_player_render(p, &transport, frames, ev, 256);
 *   bk_unit_process_events(mix_class, mix, NULL, out, frames, ev, n, &transport);
 *   bk_transport_advance(&transport, frames, sample_rate);
 */
#ifndef BEKKR_SEQUENCE_H
#define BEKKR_SEQUENCE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── Sequences ────────────────────────────────────────────────────── */

typedef struct bk_seq_note {
    double start;      /* beats from the start of the sequence */
    double length;     /* beats, > 0 */
    float  key;        /* note number, 60 = middle C; fractional is fine */
    float  velocity;   /* 0 .. 1 */
    int    target;     /* bk_event target: 0 = the unit itself, or a mixer source strip */
} bk_seq_note;

/* How a lane moves from a breakpoint to the next one. */
typedef enum bk_seq_curve {
    BK_SEQ_STEP = 0,   /* hold, then jump at the next point */
    BK_SEQ_LINEAR,     /* straight line */
    BK_SEQ_SMOOTH      /* S-curve (cosine): eases out and in */
} bk_seq_curve;

typedef struct bk_seq_point {
    double beat;       /* from the start of the sequence */
    float  value;      /* the param's real value */
    int    curve;      /* bk_seq_curve, toward the next point */
} bk_seq_point;

typedef struct bk_sequence bk_sequence;

/* A new empty sequence `length` beats long (> 0), or NULL. */
bk_sequence *bk_sequence_new(double length);
/* A deep copy, or NULL. */
bk_sequence *bk_sequence_clone(const bk_sequence *s);
void   bk_sequence_free(bk_sequence *s);
double bk_sequence_length(const bk_sequence *s);
void   bk_sequence_set_length(bk_sequence *s, double length);
/* Removes every note and lane. */
void   bk_sequence_clear(bk_sequence *s);

/* Adds a note, kept in start order (after notes with the same start).
 * Fails on a NaN, negative start or non-positive length. */
bk_status bk_sequence_add_note(bk_sequence *s, double start, double length,
                               float key, float velocity, int target);
int  bk_sequence_num_notes(const bk_sequence *s);
/* The notes, in start order, to read or change in place. After moving
 * starts, call bk_sequence_sort. */
bk_seq_note *bk_sequence_notes(bk_sequence *s);
const bk_seq_note *bk_sequence_notes_const(const bk_sequence *s);
void bk_sequence_remove_note(bk_sequence *s, int index);
/* Restores start order (stable) after notes were edited in place. */
void bk_sequence_sort(bk_sequence *s);

/* The lane automating `param` of `target` (with bk_event's meaning: for
 * a mixer, target 0 is a mixer param, a source strip a param of its
 * unit), created if new. Returns its index, or -1. */
int  bk_sequence_lane(bk_sequence *s, int target, int param);
int  bk_sequence_num_lanes(const bk_sequence *s);
void bk_sequence_lane_info(const bk_sequence *s, int lane, int *target, int *param);
/* Adds a breakpoint, kept in beat order; one at the same beat is
 * replaced. */
bk_status bk_sequence_add_point(bk_sequence *s, int lane, double beat, float value,
                                bk_seq_curve curve);
int  bk_sequence_num_points(const bk_sequence *s, int lane);
const bk_seq_point *bk_sequence_points(const bk_sequence *s, int lane);
void bk_sequence_clear_lane(bk_sequence *s, int lane);
/* The lane's value at `beat` (within the sequence). Before the first
 * point it holds the first point's value, after the last the last's.
 * 0 for an empty lane. */
float bk_sequence_lane_value(const bk_sequence *s, int lane, double beat);

/* Harmony markers: from `beat` on, the music is in this key and on this
 * chord (one at the same beat is replaced). The player reports the
 * marker in effect (bk_sequence_player_harmony), and the engine passes
 * it to every unit through the transport and to the game through
 * bk_engine_time, so effects and other parts can follow the chords.
 * bk_seq_progression writes them for you. */
bk_status bk_sequence_add_harmony(bk_sequence *s, double beat, const bk_harmony *h);
int  bk_sequence_num_harmonies(const bk_sequence *s);
/* Marker i (in beat order) and, if `beat` isn't NULL, its beat; NULL if
 * out of range. */
const bk_harmony *bk_sequence_harmony_marker(const bk_sequence *s, int i, double *beat);
/* The marker in effect at `beat`: the last one at or before it; before
 * the first, the last one (as a loop comes round). NULL if none. */
const bk_harmony *bk_sequence_harmony_at(const bk_sequence *s, double beat);

/* Copies `src`'s notes, points and harmony markers into `dst`, `offset` beats later
 * (lanes are matched by target and param). The length is unchanged. */
bk_status bk_sequence_merge(bk_sequence *dst, const bk_sequence *src, double offset);

/* ── Player ───────────────────────────────────────────────────────── */

#define BK_SEQ_MAX_SOUNDING 128   /* notes one player holds at once */
#define BK_SEQ_MAX_LANES    64    /* automation lanes one player follows */

typedef enum bk_seq_switch {
    BK_SEQ_SWITCH_NOW = 0,    /* at the next block */
    BK_SEQ_SWITCH_AT_LOOP     /* where the current sequence next comes round (or ends) */
} bk_seq_switch;

typedef struct bk_sequence_player bk_sequence_player;

bk_sequence_player *bk_sequence_player_new(float sample_rate);
/* Frees the player and every sequence it still owns. */
void bk_sequence_player_free(bk_sequence_player *p);

/* Song beat where the sequence's beat 0 sits (default 0). A looping
 * sequence repeats every `length` beats on either side of it; one that
 * doesn't loop plays once from there. */
void bk_sequence_player_set_origin(bk_sequence_player *p, double beat);
void bk_sequence_player_set_loop(bk_sequence_player *p, int loop);   /* default on */
/* Frames between automation updates along ramps, 1 .. 4096 (default 32). */
void bk_sequence_player_set_resolution(bk_sequence_player *p, int frames);

/* Hands `s` to the player (any thread). The player owns it from here on.
 * Returns a sequence this replaced that never played (or NULL); the
 * caller frees it. A sequence can belong to one player at a time. */
bk_sequence *bk_sequence_player_queue(bk_sequence_player *p, bk_sequence *s,
                                      bk_seq_switch when);
/* Like bk_sequence_player_queue, switching when the song reaches `beat`
 * (at once if it already has). */
bk_sequence *bk_sequence_player_queue_at(bk_sequence_player *p, bk_sequence *s, double beat);
/* Plays `s` once, starting when the song reaches `beat` (at once if it
 * already has): at the switch, the origin moves to that beat and looping
 * turns off. For stingers and fills on a player of their own. */
bk_sequence *bk_sequence_player_play_once_at(bk_sequence_player *p, bk_sequence *s, double beat);
/* A sequence the player has finished with (or NULL); call until NULL
 * and free what it returns. Any thread, one at a time. */
bk_sequence *bk_sequence_player_retired(bk_sequence_player *p);

/* Audio thread: the events for a block of `frames` samples starting at
 * `t` (the transport at the block's first sample), sorted by frame,
 * note-offs first, then params, then note-ons. Writes at most
 * `max_events`; returns how many. Events that didn't fit are counted in
 * bk_sequence_player_dropped (note-offs are kept first). */
int bk_sequence_player_render(bk_sequence_player *p, const bk_transport *t, int frames,
                              bk_event *out, int max_events);
/* Audio thread: the harmony marker in effect at the start of the last
 * block rendered, or NULL if the sequence has none. */
const bk_harmony *bk_sequence_player_harmony(const bk_sequence_player *p);
/* Events dropped so far for lack of room. */
int bk_sequence_player_dropped(const bk_sequence_player *p);
/* How many times a queued sequence has taken over (audio thread's count). */
uint32_t bk_sequence_player_switches(const bk_sequence_player *p);
/* Audio thread: thins the notes for event target `target` (-1: every
 * target without a setting of its own) to `density`, 0 .. 1: 1 plays
 * them all, 0 none. Which notes go is fixed per note: off the beat
 * first, then those on the beat (or near it: humanized timing counts),
 * downbeats of bars last, in a seeded
 * order within each, so a rising density only adds notes and a thinned
 * loop stays the same loop. Takes effect at the next note-on; notes
 * already sounding are left alone. Up to BK_SEQ_MAX_DENSITY targets. */
#define BK_SEQ_MAX_DENSITY 16
void  bk_sequence_player_set_density(bk_sequence_player *p, int target, float density);
float bk_sequence_player_density(const bk_sequence_player *p, int target);
/* Audio thread: forgets the notes it is holding without releasing them
 * (after the host has silenced the instrument some other way). */
void bk_sequence_player_reset(bk_sequence_player *p);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SEQUENCE_H */
