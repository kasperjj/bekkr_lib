/*
 * Meters: readings for display, safe to take from another thread.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Meters run on the audio thread, inside process(), and publish a
 * snapshot every few milliseconds. Any thread may read the latest
 * snapshot with the *_read() calls: a read never blocks the audio thread
 * and never sees a half-written snapshot (it retries instead). Readings
 * are in dB, ready to draw; silence reads BK_METER_FLOOR_DB, never -inf.
 *
 * Ballistics (rise, fall, hold, averaging) are computed at audio rate,
 * so a reading looks the same however often it is taken. Values marked
 * "since reset" latch until a reset, which any thread may request; the
 * audio thread carries it out at its next block.
 *
 * Stereo readings are [0] left, [1] right.
 *
 * bk_level_meter is the level meter's engine, embedded in units (the
 * level_meter unit, every bk_channel). Use it directly only to meter a
 * signal of your own on the audio thread.
 */
#ifndef BEKKR_METER_H
#define BEKKR_METER_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The reading of silence, in dB. */
#define BK_METER_FLOOR_DB (-120.0f)

/* When a reading was taken. */
typedef struct bk_meter_stamp {
    uint64_t frames;       /* samples metered when the snapshot was published */
    uint32_t sequence;     /* snapshots published so far */
} bk_meter_stamp;

typedef struct bk_level_reading {
    float peak[2];         /* dBFS: sample peak, instant rise, falls at the set rate */
    float peak_hold[2];    /* dBFS: highest recent peak, held for the hold time */
    float rms[2];          /* dBFS: RMS averaged over the window */
    float max_peak[2];     /* dBFS: highest sample since reset */
    uint32_t clips[2];     /* samples at or over the clip level since reset */
} bk_level_reading;

/* Level meter ballistics. */
typedef struct bk_level_ballistics {
    float fall;            /* dB/s the peak falls at, 1 .. 200 (default 20) */
    float hold;            /* s a peak is held, 0 .. 10 (default 1.5) */
    float window;          /* s RMS averaging time constant, 0.01 .. 3 (default 0.3) */
    float clip;            /* dBFS at or over which a sample counts as a clip, -20 .. 6 (default 0) */
} bk_level_ballistics;

#define BK_LEVEL_BALLISTICS_DEFAULT { 20.0f, 1.5f, 0.3f, 0.0f }

/* Internal: one published snapshot, in linear terms. */
typedef struct bk_level_snapshot {
    uint64_t frames;
    float peak[2], hold[2], mean_square[2], max[2];
    uint32_t clips[2];
} bk_level_snapshot;

typedef struct bk_level_meter {
    bk_level_ballistics ballistics;
    double sample_rate;
    float  fall_mul, rms_coef, clip_level;
    int32_t hold_samples;
    float  peak[2], hold[2], mean_square[2], max[2];
    int32_t hold_left[2];
    uint32_t clips[2];
    uint64_t frames;
    int32_t until_publish;
    uint32_t reset_seen;
    volatile uint32_t reset_request;   /* written by readers */
    volatile uint32_t sequence;        /* odd while publishing */
    bk_level_snapshot snap;
} bk_level_meter;

void bk_level_meter_init(bk_level_meter *m, float sample_rate);
void bk_level_meter_set_ballistics(bk_level_meter *m, const bk_level_ballistics *b);
/* Clears everything, latched values included (audio thread). */
void bk_level_meter_clear(bk_level_meter *m);
/* Meters a block; r may be NULL for a mono signal. */
void bk_level_meter_process(bk_level_meter *m, const float *l, const float *r, int frames);
/* Meters one stereo sample. */
void bk_level_meter_tick(bk_level_meter *m, float l, float r);
/* Latest snapshot (any thread). stamp may be NULL. */
void bk_level_meter_read(const bk_level_meter *m, bk_meter_stamp *stamp, bk_level_reading *out);
/* Asks the audio thread to clear the "since reset" values (any thread). */
void bk_level_meter_request_reset(bk_level_meter *m);

/* Linear helpers for meter values: the floor for anything at or below
 * it. */
float bk_meter_db(float amplitude);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_METER_H */
