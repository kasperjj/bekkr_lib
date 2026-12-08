/*
 * bk_stutter — micro-tape slice looper.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A two-second tape loop of the input, cut into 1..16 equal slices. The
 * playhead loops inside the selected slice, so you hear a fragment of
 * the recent past repeating: stutters, glitches, chopped-up phrases.
 * Step `position` with a sequencer or a sample-and-hold for random
 * splice playback, sweep it with an LFO to walk through the slices in
 * order. Speed is signed, so slices can play backwards, slow, or
 * frozen in place. Freeze stops recording, leaving a stable snapshot to
 * chop. The output is entirely the loop (no dry signal). Mono in, mono
 * out.
 *
 * Speed while recording: the slices sit at fixed distances behind the
 * moving write head, so while recording a speed of 0 plays the input
 * delayed at normal speed and speed s plays at (1 + s)× (s = -1 holds a
 * single moment). While frozen, speed is the playback rate directly
 * (1 = normal, -1 = reversed, 2 = double).
 *
 * Topology: 2 s ring buffer, linear-interpolated playhead. Within ~3 ms
 * of either slice edge the read blends with the opposite edge so the
 * loop seam is smooth; moving to another slice crossfades the old and
 * new playheads over ~6 ms (equal power).
 *
 * Reset: like a tape machine's stop, reset keeps the recording while
 * freeze is on and clears it otherwise.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_stutter_memory_size() (about 350 KB at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_stutter_memory_size(48000.0f);
 *   bk_stutter s;
 *   bk_stutter_init(&s, 48000.0f, malloc(size), size);
 *   bk_stutter_set_param(&s, BK_STUTTER_SLICES, 8);
 *   bk_stutter_set_param(&s, BK_STUTTER_POSITION, 3);
 *   bk_stutter_process(&s, buf, buf, n);
 */
#ifndef BEKKR_STUTTER_H
#define BEKKR_STUTTER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_stutter_param {
    BK_STUTTER_SLICES = 0,  /* int, 1 .. 16, default 4 */
    BK_STUTTER_POSITION,    /* int, 0 .. 15, default 0: slice to loop (clamped to slices − 1) */
    BK_STUTTER_SPEED,       /* -2 .. 2, default 1: playhead rate (see above) */
    BK_STUTTER_FREEZE,      /* bool, default 0: stop recording */
    BK_STUTTER_NUM_PARAMS
} bk_stutter_param;

typedef struct bk_stutter {
    float  params[BK_STUTTER_NUM_PARAMS];
    double sample_rate;
    int    edge_len;     /* slice-edge blend, ~3 ms */
    int    xfade_len;    /* slice-change crossfade, ~6 ms */
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double chrono;       /* playhead, samples from the oldest sample */
    int    cur_slice;
    int    prev_slices;  /* slice count last sample; 0 after reset */
    int    old_slice;    /* slice fading out */
    double old_chrono;
    int    xfade_left;
} bk_stutter;

size_t bk_stutter_memory_size(float sample_rate);
bk_status bk_stutter_init(bk_stutter *s, float sample_rate, void *memory, size_t memory_size);
void  bk_stutter_reset(bk_stutter *s);
void  bk_stutter_set_param(bk_stutter *s, int param, float value);
float bk_stutter_get_param(const bk_stutter *s, int param);
float bk_stutter_tick(bk_stutter *s, float in);
void  bk_stutter_process(bk_stutter *s, const float *in, float *out, int frames);

extern const bk_unit_class bk_stutter_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_STUTTER_H */
