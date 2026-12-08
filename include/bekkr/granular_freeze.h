/*
 * bk_granular_freeze — note-held granular freeze.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Play a note and the last second of input is captured; while the note
 * is held, a stream of grains keeps reading from that frozen slice and
 * the input is no longer recorded, so the moment hangs in the air as a
 * sustained texture. Release the note and the remaining grains finish
 * their envelopes, then the unit passes the input straight through.
 * Amount couples grain size and density, scatter spreads grain start
 * points across the captured second (0 = a locked loop, 1 = a chaotic
 * cloud), pitch transposes the grains. Freeze a chord and sustain it
 * under changing harmony. Mono in, mono out.
 *
 * Notes: bk_granular_freeze_note_on() freezes, note_off() releases.
 * Several held notes are counted; the freeze ends with the last release.
 * Each note-on recaptures and restarts the grain stream (retrigger).
 * Through the generic class the frequency only identifies the note:
 * note_off releases that held note and is ignored for any other, so
 * overlapping (legato) notes keep the freeze. Velocity is ignored.
 *
 * Topology: 2 s ring buffer, recording only while not frozen. Up to 16
 * Hann-windowed, Hermite-read grains spawn while frozen, from a window
 * of up to 1 s before the freeze point; the sum is scaled by
 * 1/sqrt(density). With no freeze and no sounding grain the input
 * passes through untouched, whatever the mix.
 *
 * Randomness: per-instance generator; bk_granular_freeze_seed() makes a
 * run reproducible and reset rewinds to the last seed.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_granular_freeze_memory_size() (about 350 KB at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_granular_freeze_memory_size(48000.0f);
 *   bk_granular_freeze f;
 *   bk_granular_freeze_init(&f, 48000.0f, malloc(size), size);
 *   bk_granular_freeze_process(&f, buf, buf, n);  // records
 *   bk_granular_freeze_note_on(&f);
 *   bk_granular_freeze_process(&f, buf, buf, n);  // frozen cloud
 *   bk_granular_freeze_note_off(&f);
 */
#ifndef BEKKR_GRANULAR_FREEZE_H
#define BEKKR_GRANULAR_FREEZE_H

#include "bekkr/granular.h"  /* bk_granular_grain */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_granular_freeze_param {
    BK_GRANULAR_FREEZE_AMOUNT = 0,  /* 0 .. 1, default 0.5: grain size + density */
    BK_GRANULAR_FREEZE_SCATTER,     /* 0 .. 1, default 0.6: start-point spread */
    BK_GRANULAR_FREEZE_PITCH,       /* st, -24 .. 24, default 0 */
    BK_GRANULAR_FREEZE_MIX,         /* 0 .. 1 (dry .. wet), default 0.8 */
    BK_GRANULAR_FREEZE_NUM_PARAMS
} bk_granular_freeze_param;

/* Held notes tracked for the generic note_off (the oldest is dropped
 * beyond this). */
#define BK_GRANULAR_FREEZE_MAX_NOTES 16

typedef struct bk_granular_freeze {
    float  params[BK_GRANULAR_FREEZE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double base_ratio;
    int    size_samples;
    double density;
    int    spawn_interval;
    int    min_back, max_back, center_back, spread;
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    int    clock;
    bk_granular_grain grains[BK_GRANULAR_NUM_GRAINS];
    int    frozen;
    int    capture_pos;
    int    held_notes;   /* entries in notes[] */
    float  notes[BK_GRANULAR_FREEZE_MAX_NOTES];   /* held note frequencies */
    uint32_t seed, rng;
} bk_granular_freeze;

size_t bk_granular_freeze_memory_size(float sample_rate);
bk_status bk_granular_freeze_init(bk_granular_freeze *f, float sample_rate, void *memory,
                                  size_t memory_size);
/* Clears the buffer and releases any freeze. */
void  bk_granular_freeze_reset(bk_granular_freeze *f);
/* Seed the grain randomness: the sequence restarts from `seed` now and
 * at every reset. 0 selects the default seed. */
void  bk_granular_freeze_seed(bk_granular_freeze *f, uint32_t seed);
void  bk_granular_freeze_set_param(bk_granular_freeze *f, int param, float value);
float bk_granular_freeze_get_param(const bk_granular_freeze *f, int param);
/* Capture the last second and hold it (counts held notes). */
void  bk_granular_freeze_note_on(bk_granular_freeze *f);
/* Release the most recent held note; the freeze ends when none are
 * left. */
void  bk_granular_freeze_note_off(bk_granular_freeze *f);
/* 1 while frozen. */
int   bk_granular_freeze_is_frozen(const bk_granular_freeze *f);
float bk_granular_freeze_tick(bk_granular_freeze *f, float in);
void  bk_granular_freeze_process(bk_granular_freeze *f, const float *in, float *out, int frames);
/* Nonzero while frozen or while released grains are still finishing.
 * When idle the unit passes its input straight through. */
int   bk_granular_freeze_active(const bk_granular_freeze *f);

extern const bk_unit_class bk_granular_freeze_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_GRANULAR_FREEZE_H */
