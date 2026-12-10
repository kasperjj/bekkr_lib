/*
 * bk_engine — runs a sound world on the audio thread and takes commands
 * from the game (or any other thread).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The engine owns one instance of a root unit (usually a bk_mixer), the
 * transport, and a set of sequence players for the music. The audio
 * callback calls bk_engine_process(); everything else talks to the
 * engine through commands, which any thread may send at any time:
 * notes, params, tempo, play/stop, and sequences for the players. A
 * command lands at the start of the next block, or, quantized, exactly
 * on the next beat, bar or any other grid of beats, so music and game
 * events meet on the beat.
 *
 * The engine reports where the music is (bk_engine_time), from any
 * thread, so the game can sync to it. Meters inside the root unit are
 * readable from any thread as usual (bk_engine_unit to find them).
 *
 * Ownership: a sequence handed to the engine belongs to it (unless the
 * command fails: then it stays the caller's). Call bk_engine_collect()
 * from one thread now and then to free the sequences the engine has
 * finished with; the audio thread never allocates or frees.
 *
 * Commands are sent through a lock-free queue (BK_ENGINE_QUEUE slots);
 * a command that finds it full returns 0 and does nothing.
 *
 * Setup (before the first bk_engine_process): create the engine, set up
 * the root instance through bk_engine_unit, add players. After that,
 * only commands and the readouts are thread-safe.
 *
 * Example:
 *   bk_engine *e = bk_engine_new(mix_class, 48000.0f);
 *   int music = bk_engine_add_player(e), stinger = bk_engine_add_player(e);
 *   bk_engine_queue(e, music, explore_loop, BK_NOW);
 *   bk_engine_play(e, 1);
 *   // audio callback:
 *   bk_engine_process(e, NULL, out, frames);
 *   // game thread:
 *   bk_engine_queue(e, music, combat_loop, BK_NEXT_BAR);
 *   bk_engine_play_once(e, stinger, alarm, BK_NEXT_BEAT);
 *   bk_engine_note_on(e, coin_strip, 76.0f, 0.8f, BK_NEXT_SIXTEENTH);
 *   bk_engine_collect(e);
 */
#ifndef BEKKR_ENGINE_H
#define BEKKR_ENGINE_H

#include <stdint.h>

#include "bekkr/core.h"
#include "bekkr/sequence.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_ENGINE_MAX_PLAYERS 16
#define BK_ENGINE_QUEUE       1024   /* command slots */
#define BK_ENGINE_SCHEDULED   256    /* quantized events waiting for their beat */
#define BK_ENGINE_GROUP       8      /* sequences in one bk_engine_queue_group */
#define BK_ENGINE_MAX_MACROS  8
#define BK_ENGINE_MAX_MAPS    64     /* macro targets, all macros together */

/* When a command lands: now, or on the next multiple of a number of
 * beats (on it if the music is exactly there). While the transport is
 * stopped, everything lands now. */
#define BK_NOW            0.0
#define BK_NEXT_SIXTEENTH 0.25
#define BK_NEXT_EIGHTH    0.5
#define BK_NEXT_BEAT      1.0
#define BK_NEXT_BAR       (-1.0)   /* by the time signature */
#define BK_AT_LOOP        (-2.0)   /* bk_engine_queue: where the player's sequence comes round */

typedef struct bk_engine bk_engine;

/* A new engine running an instance of `root` (which must outlive it). */
bk_engine *bk_engine_new(const bk_unit_class *root, float sample_rate);
/* Frees the engine, its root instance and every sequence it holds. */
void bk_engine_free(bk_engine *e);

/* The root instance: set it up before starting; afterwards only for
 * reading its meters. */
void *bk_engine_unit(bk_engine *e);
/* Adds a sequence player (setup only). Returns its index, or -1. */
int  bk_engine_add_player(bk_engine *e);

/* ── Macros ───────────────────────────────────────────────────────
 *
 * A macro is one control, 0 .. 1, that moves many things at once: the
 * game sets "tension" and the drums fade in, the hats fill out, the pad
 * opens and the reverb tightens. Each mapping covers a window of the
 * macro's range (from .. to) and moves its target from lo to hi across
 * it, staying at lo below the window and at hi above; two layers with
 * mirrored fade windows crossfade at equal power.
 *
 * Targets: a param, through a param event (a mixer strip's fader,
 * pan, send, insert or source param; anything bk_engine_param reaches),
 * updated every 64 frames while the macro moves; or a player's note
 * density (bk_sequence_player_set_density) for one event target, or all
 * (-1), updated every block. */
typedef enum bk_macro_kind {
    BK_MACRO_PARAM = 0,    /* target: event target, param: param index */
    BK_MACRO_DENSITY       /* target: player, param: event target whose notes thin, or -1 */
} bk_macro_kind;

typedef enum bk_macro_shape {
    BK_MACRO_LINEAR = 0,   /* straight from lo to hi */
    BK_MACRO_EXP,          /* in equal ratios (Hz, seconds); lo and hi > 0 */
    BK_MACRO_FADE          /* lo, hi in dB: an equal-power fade (-80 is silence) */
} bk_macro_shape;

typedef struct bk_macro_map {
    bk_macro_kind  kind;
    int            target;
    int            param;
    float          from, to;   /* the part of the macro's range that moves it */
    float          lo, hi;     /* its value at `from` and at `to` */
    bk_macro_shape shape;
} bk_macro_map;

/* Adds a macro starting at `value` (setup only). Returns its index, or -1. */
int bk_engine_add_macro(bk_engine *e, float value);
/* Maps a macro to a target (setup only). BK_OK or BK_ERR_ARGUMENT. */
bk_status bk_engine_macro_map(bk_engine *e, int macro, const bk_macro_map *map);
/* The value a mapping gives at macro value `v`. */
float bk_macro_map_value(const bk_macro_map *map, float v);

/* Audio thread: runs `frames` samples (any count; split internally). `in`
 * feeds the root's inputs (NULL for none). */
void bk_engine_process(bk_engine *e, const float *const *in, float *const *out, int frames);

/* ── Commands (any thread; 1 if sent, 0 if the queue was full) ───── */

/* An event for the root (bk_event's meaning; its frame is ignored). */
int bk_engine_event(bk_engine *e, const bk_event *event, double when);
int bk_engine_note_on(bk_engine *e, int target, float key, float velocity, double when);
int bk_engine_note_off(bk_engine *e, int target, float key, double when);
int bk_engine_param(bk_engine *e, int target, int param, float value, double when);
/* Fires sound effect `effect` of the bk_sfx unit at `target` (its strip
 * in a mixer), at x, y relative to the listener, `pitch` semitones off
 * its key. Quantize it to land effects on the music's grid. */
int bk_engine_sfx(bk_engine *e, int target, int effect, float x, float y, float pitch,
                  float velocity, double when);

int bk_engine_play(bk_engine *e, int playing);
/* Moves the song position; the players release what they hold. */
int bk_engine_seek(bk_engine *e, double beat);
int bk_engine_tempo(bk_engine *e, double bpm, double when);
int bk_engine_time_signature(bk_engine *e, int beats_per_bar, int beat_unit);

/* Hands `s` to `player`, taking over at `when` (or BK_AT_LOOP). The
 * player keeps looping as it was set. */
int bk_engine_queue(bk_engine *e, int player, bk_sequence *s, double when);
/* Several players switch together, at the same beat: sections of
 * stems, a layer set for a new mood. n <= BK_ENGINE_GROUP. */
int bk_engine_queue_group(bk_engine *e, const int *players, bk_sequence *const *seqs, int n,
                          double when);
/* Plays `s` once on `player`, starting at `when`: a stinger, a fill, an
 * ending. The player then falls silent (and stops looping). */
int bk_engine_play_once(bk_engine *e, int player, bk_sequence *s, double when);
/* Loop on or off for a player, from the next block. */
int bk_engine_player_loop(bk_engine *e, int player, int loop);
/* Song beat where a looping player's sequence starts (bar 1 of it). */
int bk_engine_player_origin(bk_engine *e, int player, double beat);

/* Moves macro `macro` to `value` (0 .. 1) over `seconds` (0: at once),
 * starting at `when`: tension that builds over two bars from the next
 * downbeat, or drops at once when the fight ends. */
int bk_engine_macro(bk_engine *e, int macro, float value, double seconds, double when);

/* Harmony: the engine passes the current harmony to every unit (through
 * the transport) and reports it in bk_engine_time. It comes from the
 * harmony markers of the sequence on `player` (default 0; -1: none);
 * when that has none, from the last bk_engine_harmony (NULL clears it). */
int bk_engine_harmony_player(bk_engine *e, int player);
int bk_engine_harmony(bk_engine *e, const bk_harmony *h);

/* Frees the sequences the engine has finished with. Call it from one
 * thread at a time, e.g. once per game frame. */
void bk_engine_collect(bk_engine *e);

/* ── Readout (any thread) ─────────────────────────────────────────── */

typedef struct bk_music_time {
    int64_t  frames;          /* frames processed */
    uint32_t sequence;        /* blocks processed */
    double   beat;            /* song position in quarter notes */
    double   tempo;           /* BPM */
    int      playing;
    int      bar;             /* 0-based */
    double   beat_in_bar;     /* 0 .. beats_per_bar, in beats of the time signature */
    int      beats_per_bar, beat_unit;
    int      num_macros;
    float    macro[BK_ENGINE_MAX_MACROS];   /* where each macro is now */
    int      has_harmony;     /* harmony below is valid */
    bk_harmony harmony;       /* key, scale and the chord playing now */
    int      num_players;
    uint32_t switches[BK_ENGINE_MAX_PLAYERS];   /* times a queued sequence took over, per player */
} bk_music_time;

/* Where the music was at the end of the last block. */
void bk_engine_time(const bk_engine *e, bk_music_time *out);
/* Commands that found the queue full, and quantized events that found
 * no room to wait, so far. */
int  bk_engine_dropped(const bk_engine *e);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ENGINE_H */
